// Standalone Zero-DLL Live2D Cubism .moc3 extractor for LangRig v1.
// Default backend ("native") parses & evaluates .moc3 v1..v6 directly in pure C++20
// with ZERO proprietary DLLs or headers required. Optionally supports dynamically
// loading official Live2DCubismCore.dll via `--backend cubism-core`.
//
// Usage:
//   moc3_extractor.exe --input <model.model3.json> --out-dir <dir>
//                      [--backend auto|native|cubism-core]
//                      [--cubism-core <Live2DCubismCore.dll>]
//                      [--height 1328] [--native-canvas] [--include-hidden]

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include "../src/moc3_native_parser.hpp"
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;
using json = nlohmann::json;
using Microsoft::WRL::ComPtr;

namespace {

// ---------------------------------------------------------------------------
// Minimal Cubism Core C ABI definitions (runtime-loaded via GetProcAddress)
// ---------------------------------------------------------------------------

struct csmMoc;
struct csmModel;

struct csmVector2 {
  float X;
  float Y;
};

struct csmVector4 {
  float X;
  float Y;
  float Z;
  float W;
};

constexpr unsigned int kCsmAlignofMoc = 64;
constexpr unsigned int kCsmAlignofModel = 16;

// Constant flags
constexpr unsigned char kCsmBlendAdditive = 1 << 0;
constexpr unsigned char kCsmBlendMultiplicative = 1 << 1;
constexpr unsigned char kCsmIsDoubleSided = 1 << 2;
constexpr unsigned char kCsmIsInvertedMask = 1 << 3;

// Dynamic flags
constexpr unsigned char kCsmIsVisible = 1 << 0;

struct CubismCoreApi {
  HMODULE module = nullptr;

  using FnGetVersion = unsigned int (*)();
  using FnGetLatestMocVersion = unsigned int (*)();
  using FnGetMocVersion = unsigned int (*)(const void*, unsigned int);
  using FnHasMocConsistency = int (*)(void*, unsigned int);
  using FnReviveMocInPlace = csmMoc* (*)(void*, unsigned int);
  using FnGetSizeofModel = unsigned int (*)(const csmMoc*);
  using FnInitializeModelInPlace = csmModel* (*)(const csmMoc*, void*, unsigned int);
  using FnReadCanvasInfo = void (*)(const csmModel*, csmVector2*, csmVector2*, float*);
  using FnGetCount = int (*)(const csmModel*);
  using FnGetIds = const char** (*)(const csmModel*);
  using FnGetFloats = const float* (*)(const csmModel*);
  using FnGetMutFloats = float* (*)(csmModel*);
  using FnGetInts = const int* (*)(const csmModel*);
  using FnGetBytes = const unsigned char* (*)(const csmModel*);
  using FnGetMasks = const int** (*)(const csmModel*);
  using FnGetVec2Arrays = const csmVector2** (*)(const csmModel*);
  using FnGetU16Arrays = const unsigned short** (*)(const csmModel*);
  using FnGetVec4Array = const csmVector4* (*)(const csmModel*);
  using FnGetBlendModes = const int* (*)(const csmModel*);
  using FnVoidModel = void (*)(csmModel*);

  FnGetVersion getVersion = nullptr;
  FnGetLatestMocVersion getLatestMocVersion = nullptr;
  FnGetMocVersion getMocVersion = nullptr;
  FnHasMocConsistency hasMocConsistency = nullptr;  // optional
  FnReviveMocInPlace reviveMocInPlace = nullptr;
  FnGetSizeofModel getSizeofModel = nullptr;
  FnInitializeModelInPlace initializeModelInPlace = nullptr;
  FnReadCanvasInfo readCanvasInfo = nullptr;

  FnGetCount getParameterCount = nullptr;
  FnGetIds getParameterIds = nullptr;
  FnGetFloats getParameterMinimumValues = nullptr;
  FnGetFloats getParameterMaximumValues = nullptr;
  FnGetFloats getParameterDefaultValues = nullptr;
  FnGetMutFloats getParameterValues = nullptr;

  FnGetCount getPartCount = nullptr;
  FnGetIds getPartIds = nullptr;
  FnGetMutFloats getPartOpacities = nullptr;
  FnGetInts getPartParentPartIndices = nullptr;  // optional (Core 4.0+)

  FnGetCount getDrawableCount = nullptr;
  FnGetIds getDrawableIds = nullptr;
  FnGetBytes getDrawableConstantFlags = nullptr;
  FnGetBytes getDrawableDynamicFlags = nullptr;
  FnGetInts getDrawableTextureIndices = nullptr;
  FnGetInts getDrawableDrawOrders = nullptr;
  FnGetInts getDrawableRenderOrders = nullptr;
  FnGetFloats getDrawableOpacities = nullptr;
  FnGetInts getDrawableMaskCounts = nullptr;
  FnGetMasks getDrawableMasks = nullptr;
  FnGetInts getDrawableVertexCounts = nullptr;
  FnGetVec2Arrays getDrawableVertexPositions = nullptr;
  FnGetVec2Arrays getDrawableVertexUvs = nullptr;
  FnGetInts getDrawableIndexCounts = nullptr;
  FnGetU16Arrays getDrawableIndices = nullptr;

  // Optional Cubism 4.2 / 5.x exports
  FnGetVec4Array getDrawableMultiplyColors = nullptr;
  FnGetVec4Array getDrawableScreenColors = nullptr;
  FnGetInts getDrawableParentPartIndices = nullptr;
  FnGetBlendModes getDrawableBlendModes = nullptr;

  FnVoidModel resetDrawableDynamicFlags = nullptr;
  FnVoidModel updateModel = nullptr;

  ~CubismCoreApi() {
    if (module) FreeLibrary(module);
  }

  template <typename T>
  bool BindReq(T& fn, const char* name, std::string& err) {
    fn = reinterpret_cast<T>(GetProcAddress(module, name));
    if (!fn) {
      err = std::string("Missing required Cubism Core export: ") + name;
      return false;
    }
    return true;
  }

  template <typename T>
  void BindOpt(T& fn, const char* name) {
    fn = reinterpret_cast<T>(GetProcAddress(module, name));
  }

  bool Load(const fs::path& dllPath, std::string& err) {
    module = LoadLibraryW(dllPath.c_str());
    if (!module) {
      DWORD code = GetLastError();
      const auto u8 = dllPath.u8string();
      err = "Failed to load Live2DCubismCore.dll from \"" + std::string(u8.begin(), u8.end()) +
            "\" (Win32 error " + std::to_string(code) + ")";
      return false;
    }

    if (!BindReq(getVersion, "csmGetVersion", err)) return false;
    if (!BindReq(getLatestMocVersion, "csmGetLatestMocVersion", err)) return false;
    if (!BindReq(getMocVersion, "csmGetMocVersion", err)) return false;
    BindOpt(hasMocConsistency, "csmHasMocConsistency");
    if (!BindReq(reviveMocInPlace, "csmReviveMocInPlace", err)) return false;
    if (!BindReq(getSizeofModel, "csmGetSizeofModel", err)) return false;
    if (!BindReq(initializeModelInPlace, "csmInitializeModelInPlace", err)) return false;
    if (!BindReq(readCanvasInfo, "csmReadCanvasInfo", err)) return false;

    if (!BindReq(getParameterCount, "csmGetParameterCount", err)) return false;
    if (!BindReq(getParameterIds, "csmGetParameterIds", err)) return false;
    if (!BindReq(getParameterMinimumValues, "csmGetParameterMinimumValues", err)) return false;
    if (!BindReq(getParameterMaximumValues, "csmGetParameterMaximumValues", err)) return false;
    if (!BindReq(getParameterDefaultValues, "csmGetParameterDefaultValues", err)) return false;
    if (!BindReq(getParameterValues, "csmGetParameterValues", err)) return false;

    if (!BindReq(getPartCount, "csmGetPartCount", err)) return false;
    if (!BindReq(getPartIds, "csmGetPartIds", err)) return false;
    if (!BindReq(getPartOpacities, "csmGetPartOpacities", err)) return false;
    BindOpt(getPartParentPartIndices, "csmGetPartParentPartIndices");

    if (!BindReq(getDrawableCount, "csmGetDrawableCount", err)) return false;
    if (!BindReq(getDrawableIds, "csmGetDrawableIds", err)) return false;
    if (!BindReq(getDrawableConstantFlags, "csmGetDrawableConstantFlags", err)) return false;
    if (!BindReq(getDrawableDynamicFlags, "csmGetDrawableDynamicFlags", err)) return false;
    if (!BindReq(getDrawableTextureIndices, "csmGetDrawableTextureIndices", err)) return false;
    if (!BindReq(getDrawableDrawOrders, "csmGetDrawableDrawOrders", err)) return false;
    BindOpt(getDrawableRenderOrders, "csmGetDrawableRenderOrders");
    if (!getDrawableRenderOrders) BindOpt(getDrawableRenderOrders, "csmGetRenderOrders");
    if (!BindReq(getDrawableOpacities, "csmGetDrawableOpacities", err)) return false;
    if (!BindReq(getDrawableMaskCounts, "csmGetDrawableMaskCounts", err)) return false;
    if (!BindReq(getDrawableMasks, "csmGetDrawableMasks", err)) return false;
    if (!BindReq(getDrawableVertexCounts, "csmGetDrawableVertexCounts", err)) return false;
    if (!BindReq(getDrawableVertexPositions, "csmGetDrawableVertexPositions", err)) return false;
    if (!BindReq(getDrawableVertexUvs, "csmGetDrawableVertexUvs", err)) return false;
    if (!BindReq(getDrawableIndexCounts, "csmGetDrawableIndexCounts", err)) return false;
    if (!BindReq(getDrawableIndices, "csmGetDrawableIndices", err)) return false;

    BindOpt(getDrawableMultiplyColors, "csmGetDrawableMultiplyColors");
    BindOpt(getDrawableScreenColors, "csmGetDrawableScreenColors");
    BindOpt(getDrawableParentPartIndices, "csmGetDrawableParentPartIndices");
    BindOpt(getDrawableBlendModes, "csmGetDrawableBlendModes");

    if (!BindReq(resetDrawableDynamicFlags, "csmResetDrawableDynamicFlags", err)) return false;
    if (!BindReq(updateModel, "csmUpdateModel", err)) return false;
    return true;
  }
};

// ---------------------------------------------------------------------------
// Utility Helpers
// ---------------------------------------------------------------------------

std::wstring Utf8ToWide(const std::string& s) {
  if (s.empty()) return {};
  int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  if (needed <= 0) return {};
  std::wstring out(static_cast<size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
  return out;
}

std::string WideToUtf8(const std::wstring& s) {
  if (s.empty()) return {};
  int needed = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
  if (needed <= 0) return {};
  std::string out(static_cast<size_t>(needed), '\0');
  WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed, nullptr, nullptr);
  return out;
}

fs::path GetExeDir() {
  wchar_t buf[MAX_PATH * 4]{};
  DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
  if (len == 0) return fs::current_path();
  return fs::path(buf).parent_path();
}

std::optional<json> ReadJsonFile(const fs::path& p) {
  std::ifstream ifs(p, std::ios::binary);
  if (!ifs) return std::nullopt;
  std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
  // Strip UTF-8 BOM if present
  if (content.size() >= 3 && static_cast<unsigned char>(content[0]) == 0xEF &&
      static_cast<unsigned char>(content[1]) == 0xBB &&
      static_cast<unsigned char>(content[2]) == 0xBF) {
    content.erase(0, 3);
  }
  json j = json::parse(content, nullptr, false);
  if (j.is_discarded()) return std::nullopt;
  return j;
}

std::string CubismBlendModeToLangRig(int csmBlendMode, unsigned char constFlags) {
  // Cubism 5 csmColorBlendType enum (0..17)
  if (csmBlendMode >= 0) {
    switch (csmBlendMode) {
      case 0: return "normal";
      case 1: return "linear_dodge";  // AddCompat
      case 2: return "multiply";      // MulCompat
      case 3: return "linear_dodge";  // Add
      case 4: return "glow";          // AddGlow
      case 5: return "darken";
      case 6: return "multiply";
      case 7: return "color_burn";
      case 8: return "linear_burn";
      case 9: return "lighten";
      case 10: return "screen";
      case 11: return "color_dodge";
      case 12: return "overlay";
      case 13: return "soft_light";
      case 14: return "hard_light";
      case 15: return "linear_light";
      case 16: return "hue";
      case 17: return "color";
      default: break;
    }
  }
  if (constFlags & kCsmBlendAdditive) return "linear_dodge";
  if (constFlags & kCsmBlendMultiplicative) return "multiply";
  return "normal";
}

// ---------------------------------------------------------------------------
// WIC RGBA Image Loader
// ---------------------------------------------------------------------------

struct RgbaImage {
  int width = 0;
  int height = 0;
  std::vector<uint8_t> pixels;  // Straight RGBA, row 0 = top
};

bool LoadImageWic(IWICImagingFactory* factory, const fs::path& filePath, RgbaImage& out, std::string& err) {
  ComPtr<IWICBitmapDecoder> decoder;
  HRESULT hr = factory->CreateDecoderFromFilename(
      filePath.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder);
  if (FAILED(hr)) {
    err = "WIC failed to open texture: " + WideToUtf8(filePath.wstring());
    return false;
  }
  ComPtr<IWICBitmapFrameDecode> frame;
  hr = decoder->GetFrame(0, &frame);
  if (FAILED(hr)) {
    err = "WIC failed to read frame 0: " + WideToUtf8(filePath.wstring());
    return false;
  }
  UINT w = 0, h = 0;
  frame->GetSize(&w, &h);
  if (w == 0 || h == 0) {
    err = "Texture has zero dimensions: " + WideToUtf8(filePath.wstring());
    return false;
  }
  ComPtr<IWICFormatConverter> converter;
  hr = factory->CreateFormatConverter(&converter);
  if (FAILED(hr)) {
    err = "WIC CreateFormatConverter failed";
    return false;
  }
  hr = converter->Initialize(
      frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0,
      WICBitmapPaletteTypeCustom);
  if (FAILED(hr)) {
    err = "WIC format conversion to 32bppRGBA failed: " + WideToUtf8(filePath.wstring());
    return false;
  }
  out.width = static_cast<int>(w);
  out.height = static_cast<int>(h);
  out.pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
  hr = converter->CopyPixels(
      nullptr, w * 4, static_cast<UINT>(out.pixels.size()), out.pixels.data());
  if (FAILED(hr)) {
    err = "WIC CopyPixels failed: " + WideToUtf8(filePath.wstring());
    return false;
  }
  return true;
}

// ---------------------------------------------------------------------------
// 2x2 Supersampled Barycentric Triangle Rasterizer (straight RGBA output)
// ---------------------------------------------------------------------------

inline void SampleBilinearRgba(const RgbaImage& tex, float u, float v, float& outR, float& outG, float& outB, float& outA) {
  // Cubism UVs are OpenGL-origin (0,0 = bottom-left); WIC PNGs are top-down.
  // Verified against CubismEffect.fx: Out.uv.y = 1.0f - In.uv.y.
  const float tx = std::clamp(u, 0.0f, 1.0f) * static_cast<float>(tex.width) - 0.5f;
  const float ty = std::clamp(1.0f - v, 0.0f, 1.0f) * static_cast<float>(tex.height) - 0.5f;

  const int x0 = std::clamp(static_cast<int>(std::floor(tx)), 0, tex.width - 1);
  const int y0 = std::clamp(static_cast<int>(std::floor(ty)), 0, tex.height - 1);
  const int x1 = std::min(x0 + 1, tex.width - 1);
  const int y1 = std::min(y0 + 1, tex.height - 1);

  const float fx = std::clamp(tx - static_cast<float>(x0), 0.0f, 1.0f);
  const float fy = std::clamp(ty - static_cast<float>(y0), 0.0f, 1.0f);

  const uint8_t* p00 = &tex.pixels[(static_cast<size_t>(y0) * tex.width + x0) * 4];
  const uint8_t* p10 = &tex.pixels[(static_cast<size_t>(y0) * tex.width + x1) * 4];
  const uint8_t* p01 = &tex.pixels[(static_cast<size_t>(y1) * tex.width + x0) * 4];
  const uint8_t* p11 = &tex.pixels[(static_cast<size_t>(y1) * tex.width + x1) * 4];

  const float w00 = (1.0f - fx) * (1.0f - fy);
  const float w10 = fx * (1.0f - fy);
  const float w01 = (1.0f - fx) * fy;
  const float w11 = fx * fy;

  // Premultiplied bilinear interpolation prevents dark/white color-bleed fringes on transparent edges!
  const float a00 = p00[3] * (1.0f / 255.0f);
  const float a10 = p10[3] * (1.0f / 255.0f);
  const float a01 = p01[3] * (1.0f / 255.0f);
  const float a11 = p11[3] * (1.0f / 255.0f);

  const float a = w00 * a00 + w10 * a10 + w01 * a01 + w11 * a11;
  if (a <= 1e-6f) {
    outR = outG = outB = outA = 0.0f;
    return;
  }
  const float pr = (w00 * p00[0] * a00 + w10 * p10[0] * a10 + w01 * p01[0] * a01 + w11 * p11[0] * a11) * (1.0f / 255.0f);
  const float pg = (w00 * p00[1] * a00 + w10 * p10[1] * a10 + w01 * p01[1] * a01 + w11 * p11[1] * a11) * (1.0f / 255.0f);
  const float pb = (w00 * p00[2] * a00 + w10 * p10[2] * a10 + w01 * p01[2] * a01 + w11 * p11[2] * a11) * (1.0f / 255.0f);

  const float invA = 1.0f / a;
  outR = std::clamp(pr * invA, 0.0f, 1.0f);
  outG = std::clamp(pg * invA, 0.0f, 1.0f);
  outB = std::clamp(pb * invA, 0.0f, 1.0f);
  outA = std::clamp(a, 0.0f, 1.0f);
}

struct RasterResult {
  int left = 0;
  int top = 0;
  int width = 0;
  int height = 0;
  std::vector<uint8_t> rgba;
};

RasterResult RasterizeDrawable(
    const csmVector2* positions,
    const csmVector2* uvs,
    int vertexCount,
    const unsigned short* indices,
    int indexCount,
    const RgbaImage& texture,
    const csmVector4& mulColor,
    const csmVector4& scrColor,
    float canvasOriginX,
    float canvasOriginY,
    float pixelsPerUnit,
    float outScale,
    float outOffsetX,
    float outOffsetY,
    int outW,
    int outH) {
  RasterResult res;
  if (vertexCount <= 0 || indexCount < 3 || texture.width <= 0 || texture.height <= 0) return res;

  std::vector<float> sx(static_cast<size_t>(vertexCount));
  std::vector<float> sy(static_cast<size_t>(vertexCount));
  float minX = std::numeric_limits<float>::infinity();
  float minY = std::numeric_limits<float>::infinity();
  float maxX = -std::numeric_limits<float>::infinity();
  float maxY = -std::numeric_limits<float>::infinity();

  for (int i = 0; i < vertexCount; ++i) {
    const float rawPx = canvasOriginX + positions[i].X * pixelsPerUnit;
    const float rawPy = canvasOriginY - positions[i].Y * pixelsPerUnit;
    const float ox = (rawPx - outOffsetX) * outScale;
    const float oy = (rawPy - outOffsetY) * outScale;
    sx[i] = ox;
    sy[i] = oy;
    if (ox < minX) minX = ox;
    if (oy < minY) minY = oy;
    if (ox > maxX) maxX = ox;
    if (oy > maxY) maxY = oy;
  }

  const int bx0 = std::clamp(static_cast<int>(std::floor(minX)) - 1, 0, outW);
  const int by0 = std::clamp(static_cast<int>(std::floor(minY)) - 1, 0, outH);
  const int bx1 = std::clamp(static_cast<int>(std::ceil(maxX)) + 1, 0, outW);
  const int by1 = std::clamp(static_cast<int>(std::ceil(maxY)) + 1, 0, outH);
  const int bw = bx1 - bx0;
  const int bh = by1 - by0;
  if (bw <= 0 || bh <= 0) return res;

  // 2x2 subpixel accumulation buffers (premultiplied RGBA) + coverage mask to prevent double-counting shared mesh edges
  const size_t subCount = static_cast<size_t>(bw) * static_cast<size_t>(bh) * 4;
  std::vector<float> subR(subCount, 0.0f);
  std::vector<float> subG(subCount, 0.0f);
  std::vector<float> subB(subCount, 0.0f);
  std::vector<float> subA(subCount, 0.0f);
  std::vector<uint8_t> subHit(subCount, 0);

  constexpr float kSubOff[4][2] = {
      {0.25f, 0.25f},
      {0.75f, 0.25f},
      {0.25f, 0.75f},
      {0.75f, 0.75f},
  };

  const bool hasColorTint =
      std::fabs(mulColor.X - 1.0f) > 1e-4f || std::fabs(mulColor.Y - 1.0f) > 1e-4f ||
      std::fabs(mulColor.Z - 1.0f) > 1e-4f || std::fabs(scrColor.X) > 1e-4f ||
      std::fabs(scrColor.Y) > 1e-4f || std::fabs(scrColor.Z) > 1e-4f;

  for (int t = 0; t + 2 < indexCount; t += 3) {
    const int i0 = indices[t + 0];
    const int i1 = indices[t + 1];
    const int i2 = indices[t + 2];
    if (i0 >= vertexCount || i1 >= vertexCount || i2 >= vertexCount) continue;

    const float x0 = sx[i0], y0 = sy[i0];
    const float x1 = sx[i1], y1 = sy[i1];
    const float x2 = sx[i2], y2 = sy[i2];

    const float area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
    if (std::fabs(area) < 1e-6f) continue;
    const float invArea = 1.0f / area;

    const float u0 = uvs[i0].X, v0 = uvs[i0].Y;
    const float u1 = uvs[i1].X, v1 = uvs[i1].Y;
    const float u2 = uvs[i2].X, v2 = uvs[i2].Y;

    const int tx0 = std::clamp(static_cast<int>(std::floor(std::min({x0, x1, x2}))), bx0, bx1 - 1);
    const int ty0 = std::clamp(static_cast<int>(std::floor(std::min({y0, y1, y2}))), by0, by1 - 1);
    const int tx1 = std::clamp(static_cast<int>(std::ceil(std::max({x0, x1, x2}))), bx0, bx1 - 1);
    const int ty1 = std::clamp(static_cast<int>(std::ceil(std::max({y0, y1, y2}))), by0, by1 - 1);

    for (int py = ty0; py <= ty1; ++py) {
      const size_t rowBase = static_cast<size_t>(py - by0) * static_cast<size_t>(bw);
      for (int px = tx0; px <= tx1; ++px) {
        const size_t pixSubBase = (rowBase + static_cast<size_t>(px - bx0)) * 4;
        for (int s = 0; s < 4; ++s) {
          const size_t si = pixSubBase + static_cast<size_t>(s);
          if (subHit[si]) continue;

          const float qx = static_cast<float>(px) + kSubOff[s][0];
          const float qy = static_cast<float>(py) + kSubOff[s][1];

          const float w0 = ((x1 - qx) * (y2 - qy) - (y1 - qy) * (x2 - qx)) * invArea;
          const float w1 = ((x2 - qx) * (y0 - qy) - (y2 - qy) * (x0 - qx)) * invArea;
          const float w2 = 1.0f - w0 - w1;

          // Slight inward-inclusive tolerance prevents microscopic cracks along internal mesh edges
          if (w0 >= -1e-4f && w1 >= -1e-4f && w2 >= -1e-4f) {
            const float cw0 = std::max(0.0f, w0);
            const float cw1 = std::max(0.0f, w1);
            const float cw2 = std::max(0.0f, w2);
            const float csum = cw0 + cw1 + cw2;
            const float invSum = csum > 0.0f ? (1.0f / csum) : 1.0f;

            const float u = (cw0 * u0 + cw1 * u1 + cw2 * u2) * invSum;
            const float v = (cw0 * v0 + cw1 * v1 + cw2 * v2) * invSum;

            float r, g, b, a;
            SampleBilinearRgba(texture, u, v, r, g, b, a);
            if (hasColorTint) {
              r *= mulColor.X;
              g *= mulColor.Y;
              b *= mulColor.Z;
              r = std::clamp((r + scrColor.X) - (r * scrColor.X), 0.0f, 1.0f);
              g = std::clamp((g + scrColor.Y) - (g * scrColor.Y), 0.0f, 1.0f);
              b = std::clamp((b + scrColor.Z) - (b * scrColor.Z), 0.0f, 1.0f);
            }
            subR[si] = r * a;
            subG[si] = g * a;
            subB[si] = b * a;
            subA[si] = a;
            subHit[si] = 1;
          }
        }
      }
    }
  }

  // Downsample 2x2 subpixels into tight alpha-trimmed straight RGBA
  std::vector<uint8_t> full(static_cast<size_t>(bw) * static_cast<size_t>(bh) * 4, 0);
  int trimX0 = bw, trimY0 = bh, trimX1 = -1, trimY1 = -1;

  for (int y = 0; y < bh; ++y) {
    for (int x = 0; x < bw; ++x) {
      const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(bw) + static_cast<size_t>(x);
      const size_t si = idx * 4;
      const float a = 0.25f * (subA[si] + subA[si + 1] + subA[si + 2] + subA[si + 3]);
      const int alphaByte = std::clamp(static_cast<int>(std::lround(a * 255.0f)), 0, 255);
      if (alphaByte == 0) continue;

      const float pr = 0.25f * (subR[si] + subR[si + 1] + subR[si + 2] + subR[si + 3]);
      const float pg = 0.25f * (subG[si] + subG[si + 1] + subG[si + 2] + subG[si + 3]);
      const float pb = 0.25f * (subB[si] + subB[si + 1] + subB[si + 2] + subB[si + 3]);
      const float invA = a > 1e-6f ? (1.0f / a) : 0.0f;

      uint8_t* dst = &full[idx * 4];
      dst[0] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(pr * invA * 255.0f)), 0, 255));
      dst[1] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(pg * invA * 255.0f)), 0, 255));
      dst[2] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(pb * invA * 255.0f)), 0, 255));
      dst[3] = static_cast<uint8_t>(alphaByte);

      if (x < trimX0) trimX0 = x;
      if (y < trimY0) trimY0 = y;
      if (x > trimX1) trimX1 = x;
      if (y > trimY1) trimY1 = y;
    }
  }

  if (trimX1 < trimX0 || trimY1 < trimY0) return res;

  const int tw = trimX1 - trimX0 + 1;
  const int th = trimY1 - trimY0 + 1;
  res.left = bx0 + trimX0;
  res.top = by0 + trimY0;
  res.width = tw;
  res.height = th;
  res.rgba.resize(static_cast<size_t>(tw) * static_cast<size_t>(th) * 4);
  for (int y = 0; y < th; ++y) {
    const uint8_t* srcRow = &full[(static_cast<size_t>(trimY0 + y) * bw + trimX0) * 4];
    uint8_t* dstRow = &res.rgba[static_cast<size_t>(y) * tw * 4];
    std::memcpy(dstRow, srcRow, static_cast<size_t>(tw) * 4);
  }
  return res;
}

// ---------------------------------------------------------------------------
// Auto-Discovery of Live2DCubismCore.dll
// ---------------------------------------------------------------------------

std::optional<fs::path> DiscoverCubismCoreDll(const std::string& explicitPath) {
  auto tryPath = [](const fs::path& p) -> std::optional<fs::path> {
    std::error_code ec;
    if (!p.empty() && fs::is_regular_file(p, ec)) return fs::weakly_canonical(p, ec);
    return std::nullopt;
  };

  if (!explicitPath.empty()) {
    if (auto p = tryPath(fs::path(Utf8ToWide(explicitPath)))) return p;
    return std::nullopt;
  }

  auto getEnvW = [](const wchar_t* name) -> std::wstring {
    DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) return {};
    std::wstring buf(needed, L'\0');
    DWORD got = GetEnvironmentVariableW(name, buf.data(), needed);
    if (got == 0) return {};
    buf.resize(got);
    return buf;
  };

  if (std::wstring env = getEnvW(L"CUBISM_CORE_DLL"); !env.empty()) {
    if (auto p = tryPath(fs::path(env))) return p;
  }

  const fs::path exeDir = GetExeDir();
  if (auto p = tryPath(exeDir / L"Live2DCubismCore.dll")) return p;

  // Walk up ancestor directories looking for tools/ or repo root DLL
  fs::path cur = exeDir;
  for (int i = 0; i < 8 && !cur.empty(); ++i) {
    if (auto p = tryPath(cur / L"Live2DCubismCore.dll")) return p;
    if (auto p = tryPath(cur / L"tools" / L"Live2DCubismCore.dll")) return p;
    if (auto p = tryPath(cur / L"third_party" / L"cubism" / L"Live2DCubismCore.dll")) return p;
    fs::path parent = cur.parent_path();
    if (parent == cur) break;
    cur = parent;
  }

  // Check %USERPROFILE%\Downloads\CubismSdkForNative*
  if (std::wstring userProfile = getEnvW(L"USERPROFILE"); !userProfile.empty()) {
    fs::path dlDir = fs::path(userProfile) / L"Downloads";
    std::error_code ec;
    if (fs::is_directory(dlDir, ec)) {
      for (const auto& entry : fs::directory_iterator(dlDir, ec)) {
        if (!entry.is_directory(ec)) continue;
        std::wstring name = entry.path().filename().wstring();
        if (name.rfind(L"CubismSdkForNative", 0) == 0) {
          if (auto p = tryPath(entry.path() / L"Core" / L"dll" / L"windows" / L"x86_64" / L"Live2DCubismCore.dll")) {
            return p;
          }
        }
      }
    }
  }

  return std::nullopt;
}

// ---------------------------------------------------------------------------
// Unified Model Evaluation Backend Interface (Zero-DLL Native vs CubismCore DLL)
// ---------------------------------------------------------------------------

struct IMoc3Backend {
  virtual ~IMoc3Backend() = default;
  virtual std::string BackendName() const = 0;
  virtual uint32_t MocVersion() const = 0;
  virtual uint32_t CoreVersion() const = 0;
  virtual void ReadCanvasInfo(csmVector2* outSize, csmVector2* outOrigin, float* outPpu) const = 0;

  virtual int ParameterCount() const = 0;
  virtual const char* ParameterId(int i) const = 0;
  virtual float ParameterMin(int i) const = 0;
  virtual float ParameterMax(int i) const = 0;
  virtual float ParameterDefault(int i) const = 0;
  virtual float* ParameterValues() = 0;

  virtual int PartCount() const = 0;
  virtual const char* PartId(int i) const = 0;
  virtual int PartParentIndex(int i) const = 0;
  virtual float* PartOpacities() = 0;

  virtual int DrawableCount() const = 0;
  virtual const char* DrawableId(int i) const = 0;
  virtual unsigned char DrawableConstantFlag(int i) const = 0;
  virtual unsigned char DrawableDynamicFlag(int i) const = 0;
  virtual int DrawableTextureIndex(int i) const = 0;
  virtual int DrawableDrawOrder(int i) const = 0;
  virtual int DrawableRenderOrder(int i) const = 0;
  virtual float DrawableOpacity(int i) const = 0;
  virtual int DrawableParentPartIndex(int i) const = 0;
  virtual int DrawableBlendMode(int i) const = 0;
  virtual csmVector4 DrawableMultiplyColor(int i) const = 0;
  virtual csmVector4 DrawableScreenColor(int i) const = 0;
  virtual int DrawableMaskCount(int i) const = 0;
  virtual const int* DrawableMasks(int i) const = 0;
  virtual int DrawableVertexCount(int i) const = 0;
  virtual const csmVector2* DrawableVertexPositions(int i) const = 0;
  virtual const csmVector2* DrawableVertexUvs(int i) const = 0;
  virtual int DrawableIndexCount(int i) const = 0;
  virtual const unsigned short* DrawableIndices(int i) const = 0;

  virtual void ResetDynamicFlags() = 0;
  virtual void Update() = 0;
};

static_assert(sizeof(moc3_native::Vec2) == sizeof(csmVector2) &&
              offsetof(moc3_native::Vec2, X) == offsetof(csmVector2, X) &&
              offsetof(moc3_native::Vec2, Y) == offsetof(csmVector2, Y));

class NativeMoc3Backend final : public IMoc3Backend {
 public:
  bool Load(const std::vector<uint8_t>& bytes, std::string& err) {
    return model_.LoadFromMemory(bytes.data(), bytes.size(), err);
  }
  std::string BackendName() const override { return "native"; }
  uint32_t MocVersion() const override { return model_.GetMocVersion(); }
  uint32_t CoreVersion() const override { return 0; }
  void ReadCanvasInfo(csmVector2* outSize, csmVector2* outOrigin, float* outPpu) const override {
    moc3_native::Vec2 sz{}, orig{};
    model_.ReadCanvasInfo(sz, orig, *outPpu);
    *outSize = {sz.X, sz.Y};
    *outOrigin = {orig.X, orig.Y};
  }
  int ParameterCount() const override { return model_.GetParameterCount(); }
  const char* ParameterId(int i) const override { return model_.GetParameterId(i); }
  float ParameterMin(int i) const override { return model_.GetParameterMin(i); }
  float ParameterMax(int i) const override { return model_.GetParameterMax(i); }
  float ParameterDefault(int i) const override { return model_.GetParameterDefault(i); }
  float* ParameterValues() override { return model_.GetParameterValues(); }
  int PartCount() const override { return model_.GetPartCount(); }
  const char* PartId(int i) const override { return model_.GetPartId(i); }
  int PartParentIndex(int i) const override { return model_.GetPartParentIndex(i); }
  float* PartOpacities() override { return model_.GetPartOpacities(); }
  int DrawableCount() const override { return model_.GetDrawableCount(); }
  const char* DrawableId(int i) const override { return model_.GetDrawableId(i); }
  unsigned char DrawableConstantFlag(int i) const override { return model_.GetDrawableConstantFlag(i); }
  unsigned char DrawableDynamicFlag(int i) const override { return model_.GetDrawableDynamicFlag(i); }
  int DrawableTextureIndex(int i) const override { return model_.GetDrawableTextureIndex(i); }
  int DrawableDrawOrder(int i) const override { return model_.GetDrawableDrawOrder(i); }
  int DrawableRenderOrder(int i) const override { return model_.GetDrawableRenderOrder(i); }
  float DrawableOpacity(int i) const override { return model_.GetDrawableOpacity(i); }
  int DrawableParentPartIndex(int i) const override { return model_.GetDrawableParentPartIndex(i); }
  int DrawableBlendMode(int i) const override { return model_.GetDrawableBlendMode(i); }
  csmVector4 DrawableMultiplyColor(int i) const override {
    const auto c = model_.GetDrawableMultiplyColor(i);
    return {c.X, c.Y, c.Z, c.W};
  }
  csmVector4 DrawableScreenColor(int i) const override {
    const auto c = model_.GetDrawableScreenColor(i);
    return {c.X, c.Y, c.Z, c.W};
  }
  int DrawableMaskCount(int i) const override { return model_.GetDrawableMaskCount(i); }
  const int* DrawableMasks(int i) const override { return model_.GetDrawableMasks(i); }
  int DrawableVertexCount(int i) const override { return model_.GetDrawableVertexCount(i); }
  const csmVector2* DrawableVertexPositions(int i) const override {
    return reinterpret_cast<const csmVector2*>(model_.GetDrawableVertexPositions(i));
  }
  const csmVector2* DrawableVertexUvs(int i) const override {
    return reinterpret_cast<const csmVector2*>(model_.GetDrawableVertexUvs(i));
  }
  int DrawableIndexCount(int i) const override { return model_.GetDrawableIndexCount(i); }
  const unsigned short* DrawableIndices(int i) const override { return model_.GetDrawableIndices(i); }
  void ResetDynamicFlags() override { model_.ResetDynamicFlags(); }
  void Update() override { model_.Update(); }

 private:
  moc3_native::NativeMoc3Model model_;
};

class CubismCoreBackend final : public IMoc3Backend {
 public:
  ~CubismCoreBackend() override {
    if (modelMem_) _aligned_free(modelMem_);
    if (mocMem_) _aligned_free(mocMem_);
  }

  bool Load(const fs::path& dllPath, const std::vector<uint8_t>& bytes, std::string& err) {
    if (!api_.Load(dllPath, err)) return false;

    mocMem_ = _aligned_malloc(bytes.size(), kCsmAlignofMoc);
    if (!mocMem_) {
      err = "Out of memory allocating aligned moc3 buffer.";
      return false;
    }
    std::memcpy(mocMem_, bytes.data(), bytes.size());

    mocVersion_ = api_.getMocVersion(mocMem_, static_cast<unsigned int>(bytes.size()));
    const unsigned int latest = api_.getLatestMocVersion();
    if (mocVersion_ > latest) {
      err = ".moc3 version " + std::to_string(mocVersion_) +
            " is newer than Live2DCubismCore.dll supported version " + std::to_string(latest) + ".";
      return false;
    }
    if (api_.hasMocConsistency && !api_.hasMocConsistency(mocMem_, static_cast<unsigned int>(bytes.size()))) {
      err = ".moc3 failed Cubism Core consistency check.";
      return false;
    }
    csmMoc* moc = api_.reviveMocInPlace(mocMem_, static_cast<unsigned int>(bytes.size()));
    if (!moc) {
      err = "csmReviveMocInPlace returned null.";
      return false;
    }
    const unsigned int modelSize = api_.getSizeofModel(moc);
    modelMem_ = _aligned_malloc(modelSize, kCsmAlignofModel);
    if (!modelMem_) {
      err = "Out of memory allocating Cubism model.";
      return false;
    }
    model_ = api_.initializeModelInPlace(moc, modelMem_, modelSize);
    if (!model_) {
      err = "csmInitializeModelInPlace returned null.";
      return false;
    }
    return true;
  }

  std::string BackendName() const override { return "cubism-core"; }
  uint32_t MocVersion() const override { return mocVersion_; }
  uint32_t CoreVersion() const override { return api_.getVersion(); }
  void ReadCanvasInfo(csmVector2* outSize, csmVector2* outOrigin, float* outPpu) const override {
    api_.readCanvasInfo(model_, outSize, outOrigin, outPpu);
  }
  int ParameterCount() const override { return api_.getParameterCount(model_); }
  const char* ParameterId(int i) const override { return api_.getParameterIds(model_)[i]; }
  float ParameterMin(int i) const override { return api_.getParameterMinimumValues(model_)[i]; }
  float ParameterMax(int i) const override { return api_.getParameterMaximumValues(model_)[i]; }
  float ParameterDefault(int i) const override { return api_.getParameterDefaultValues(model_)[i]; }
  float* ParameterValues() override { return api_.getParameterValues(model_); }
  int PartCount() const override { return api_.getPartCount(model_); }
  const char* PartId(int i) const override { return api_.getPartIds(model_)[i]; }
  int PartParentIndex(int i) const override {
    return api_.getPartParentPartIndices ? api_.getPartParentPartIndices(model_)[i] : -1;
  }
  float* PartOpacities() override { return api_.getPartOpacities(model_); }
  int DrawableCount() const override { return api_.getDrawableCount(model_); }
  const char* DrawableId(int i) const override { return api_.getDrawableIds(model_)[i]; }
  unsigned char DrawableConstantFlag(int i) const override { return api_.getDrawableConstantFlags(model_)[i]; }
  unsigned char DrawableDynamicFlag(int i) const override { return api_.getDrawableDynamicFlags(model_)[i]; }
  int DrawableTextureIndex(int i) const override { return api_.getDrawableTextureIndices(model_)[i]; }
  int DrawableDrawOrder(int i) const override { return api_.getDrawableDrawOrders(model_)[i]; }
  int DrawableRenderOrder(int i) const override {
    return api_.getDrawableRenderOrders ? api_.getDrawableRenderOrders(model_)[i]
                                        : api_.getDrawableDrawOrders(model_)[i];
  }
  float DrawableOpacity(int i) const override { return api_.getDrawableOpacities(model_)[i]; }
  int DrawableParentPartIndex(int i) const override {
    return api_.getDrawableParentPartIndices ? api_.getDrawableParentPartIndices(model_)[i] : -1;
  }
  int DrawableBlendMode(int i) const override {
    return api_.getDrawableBlendModes ? api_.getDrawableBlendModes(model_)[i] : -1;
  }
  csmVector4 DrawableMultiplyColor(int i) const override {
    return api_.getDrawableMultiplyColors ? api_.getDrawableMultiplyColors(model_)[i] : csmVector4{1, 1, 1, 1};
  }
  csmVector4 DrawableScreenColor(int i) const override {
    return api_.getDrawableScreenColors ? api_.getDrawableScreenColors(model_)[i] : csmVector4{0, 0, 0, 0};
  }
  int DrawableMaskCount(int i) const override { return api_.getDrawableMaskCounts(model_)[i]; }
  const int* DrawableMasks(int i) const override { return api_.getDrawableMasks(model_)[i]; }
  int DrawableVertexCount(int i) const override { return api_.getDrawableVertexCounts(model_)[i]; }
  const csmVector2* DrawableVertexPositions(int i) const override {
    return api_.getDrawableVertexPositions(model_)[i];
  }
  const csmVector2* DrawableVertexUvs(int i) const override {
    return api_.getDrawableVertexUvs(model_)[i];
  }
  int DrawableIndexCount(int i) const override { return api_.getDrawableIndexCounts(model_)[i]; }
  const unsigned short* DrawableIndices(int i) const override { return api_.getDrawableIndices(model_)[i]; }
  void ResetDynamicFlags() override { api_.resetDrawableDynamicFlags(model_); }
  void Update() override { api_.updateModel(model_); }

 private:
  CubismCoreApi api_;
  void* mocMem_ = nullptr;
  void* modelMem_ = nullptr;
  csmModel* model_ = nullptr;
  uint32_t mocVersion_ = 0;
};

// ---------------------------------------------------------------------------
// Probe Helpers
// ---------------------------------------------------------------------------

struct DrawableGeometryStats {
  float cx = 0.0f;
  float cy = 0.0f;
  float minX = 0.0f;
  float minY = 0.0f;
  float maxX = 0.0f;
  float maxY = 0.0f;
  float width = 0.0f;
  float height = 0.0f;
  float area = 0.0f;
  float opacity = 0.0f;
  bool visible = false;
  std::vector<csmVector2> verts;
};

DrawableGeometryStats CaptureDrawableStats(
    const IMoc3Backend& backend,
    int dIdx,
    float originX,
    float originY,
    float ppu) {
  DrawableGeometryStats st;
  const int vCount = backend.DrawableVertexCount(dIdx);
  const csmVector2* vPos = backend.DrawableVertexPositions(dIdx);
  const float op = backend.DrawableOpacity(dIdx);
  const unsigned char dFlags = backend.DrawableDynamicFlag(dIdx);

  st.opacity = op;
  st.visible = (dFlags & kCsmIsVisible) != 0 && op > 1e-4f;
  if (vCount <= 0 || !vPos) return st;

  st.verts.resize(static_cast<size_t>(vCount));
  float sumX = 0.0f, sumY = 0.0f;
  float minX = std::numeric_limits<float>::infinity();
  float minY = std::numeric_limits<float>::infinity();
  float maxX = -std::numeric_limits<float>::infinity();
  float maxY = -std::numeric_limits<float>::infinity();

  for (int i = 0; i < vCount; ++i) {
    const float px = originX + vPos[i].X * ppu;
    const float py = originY - vPos[i].Y * ppu;
    st.verts[i] = {px, py};
    sumX += px;
    sumY += py;
    if (px < minX) minX = px;
    if (py < minY) minY = py;
    if (px > maxX) maxX = px;
    if (py > maxY) maxY = py;
  }

  st.cx = sumX / static_cast<float>(vCount);
  st.cy = sumY / static_cast<float>(vCount);
  st.minX = minX;
  st.minY = minY;
  st.maxX = maxX;
  st.maxY = maxY;
  st.width = std::max(0.0f, maxX - minX);
  st.height = std::max(0.0f, maxY - minY);
  st.area = st.width * st.height;
  return st;
}

struct ProbeDef {
  std::string key;
  std::vector<std::pair<int, float>> overrides;  // (paramIndex, targetValue)
};

void ApplyDefaultsAndPose(
    IMoc3Backend& backend,
    const std::vector<float>& defaultParams,
    const std::vector<float>& defaultPartOpacities) {
  float* pVals = backend.ParameterValues();
  if (pVals && !defaultParams.empty()) {
    std::memcpy(pVals, defaultParams.data(), defaultParams.size() * sizeof(float));
  }
  float* partOps = backend.PartOpacities();
  if (partOps && !defaultPartOpacities.empty()) {
    std::memcpy(partOps, defaultPartOpacities.data(), defaultPartOpacities.size() * sizeof(float));
  }
  backend.ResetDynamicFlags();
  backend.Update();
}

// Least-squares rigid 2D rotation center solver from vertex pairs (p0 -> p1) under angleZ probe:
// For pure rotation around c by angle theta:
//   p1 - c = R(theta) * (p0 - c)
// Rearranging:
//   (I - R) * c = p1 - R * p0
// Notice that (p1 - p0) is perpendicular to (mid - c), i.e. dot(p1 - p0, c) = dot(p1 - p0, 0.5 * (p0 + p1))!
// Solving the 2x2 normal equations for c directly from perpendicular bisectors requires NO knowledge of theta!
std::optional<std::pair<float, float>> EstimateRotationCenter(
    const std::vector<std::pair<csmVector2, csmVector2>>& pairs) {
  double a00 = 0, a01 = 0, a11 = 0, b0 = 0, b1 = 0;
  int used = 0;
  for (const auto& [p0, p1] : pairs) {
    const double dx = p1.X - p0.X;
    const double dy = p1.Y - p0.Y;
    const double len2 = dx * dx + dy * dy;
    if (len2 < 1.0) continue;  // skip near-static vertices
    const double mx = 0.5 * (p0.X + p1.X);
    const double my = 0.5 * (p0.Y + p1.Y);
    const double rhs = dx * mx + dy * my;
    // Normalize each equation by |d| so vertices at different radii weight smoothly
    const double invL = 1.0 / std::sqrt(len2);
    const double nx = dx * invL;
    const double ny = dy * invL;
    const double nr = rhs * invL;
    a00 += nx * nx;
    a01 += nx * ny;
    a11 += ny * ny;
    b0 += nx * nr;
    b1 += ny * nr;
    used++;
  }
  if (used < 12) return std::nullopt;
  const double det = a00 * a11 - a01 * a01;
  if (std::fabs(det) < 1e-6) return std::nullopt;
  const double cx = (a11 * b0 - a01 * b1) / det;
  const double cy = (-a01 * b0 + a00 * b1) / det;
  if (!std::isfinite(cx) || !std::isfinite(cy)) return std::nullopt;
  return std::make_pair(static_cast<float>(cx), static_cast<float>(cy));
}

}  // namespace

int main(int argc, char** argv) {
  SetConsoleOutputCP(CP_UTF8);

  std::string inputArg;
  std::string outDirArg;
  std::string backendArg = "auto";  // auto | native | cubism-core
  std::string coreDllArg;
  int targetHeight = 1328;
  bool nativeCanvas = false;
  bool includeHidden = false;

  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if ((a == "--input" || a == "-i") && i + 1 < argc) {
      inputArg = argv[++i];
    } else if ((a == "--out-dir" || a == "-o") && i + 1 < argc) {
      outDirArg = argv[++i];
    } else if (a == "--backend" && i + 1 < argc) {
      backendArg = argv[++i];
    } else if (a == "--cubism-core" && i + 1 < argc) {
      coreDllArg = argv[++i];
    } else if (a == "--height" && i + 1 < argc) {
      targetHeight = std::max(256, std::min(4096, std::atoi(argv[++i])));
    } else if (a == "--native-canvas") {
      nativeCanvas = true;
    } else if (a == "--include-hidden") {
      includeHidden = true;
    } else if (a == "--help" || a == "-h") {
      std::cout << "Usage: moc3_extractor --input <model.model3.json|.moc3> --out-dir <dir> "
                   "[--backend auto|native|cubism-core] [--cubism-core <Live2DCubismCore.dll>] "
                   "[--height 1328] [--native-canvas] [--include-hidden]\n";
      return 0;
    }
  }

  if (inputArg.empty() || outDirArg.empty()) {
    std::cerr << "Error: --input and --out-dir are required.\n";
    return 1;
  }

  const fs::path inputPath = fs::path(Utf8ToWide(inputArg));
  const fs::path outDir = fs::path(Utf8ToWide(outDirArg));
  if (!fs::exists(inputPath)) {
    std::cerr << "Error: Input file not found: " << inputArg << "\n";
    return 1;
  }

  std::string err;
  const bool useCubismCore =
      (backendArg == "cubism-core") || (backendArg == "auto" && !coreDllArg.empty());
  if (backendArg != "auto" && backendArg != "native" && backendArg != "cubism-core") {
    std::cerr << "Error: Unknown --backend \"" << backendArg
              << "\" (expected auto, native, or cubism-core).\n";
    return 1;
  }

  std::optional<fs::path> coreDllOpt;
  if (useCubismCore) {
    coreDllOpt = DiscoverCubismCoreDll(coreDllArg);
    if (!coreDllOpt.has_value()) {
      std::cerr << "Error: Live2DCubismCore.dll not found. Pass --cubism-core <path>, set CUBISM_CORE_DLL, "
                   "or use --backend native (zero-DLL built-in parser).\n";
      return 2;
    }
  }

  // 2. Parse .model3.json (or find sibling .model3.json if given .moc3)
  fs::path model3Path = inputPath;
  fs::path baseDir = inputPath.parent_path();
  fs::path mocPath;
  std::vector<fs::path> texturePaths;
  fs::path cdiPath, posePath, physicsPath;
  std::vector<std::pair<std::string, fs::path>> expFiles;
  std::vector<std::string> eyeBlinkParamIds;
  std::vector<std::string> lipSyncParamIds;
  std::string modelBaseName = WideToUtf8(inputPath.stem().wstring());

  auto stripSuffix = [](std::string s, const std::string& suf) {
    if (s.size() > suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0) {
      return s.substr(0, s.size() - suf.size());
    }
    return s;
  };
  modelBaseName = stripSuffix(modelBaseName, ".model3");

  if (inputPath.extension() == L".moc3") {
    mocPath = inputPath;
    fs::path candidateModel3 = baseDir / (Utf8ToWide(modelBaseName) + L".model3.json");
    if (fs::exists(candidateModel3)) model3Path = candidateModel3;
  }

  if (model3Path.extension() == L".json" && fs::exists(model3Path)) {
    auto model3Opt = ReadJsonFile(model3Path);
    if (!model3Opt.has_value() || !model3Opt->is_object()) {
      std::cerr << "Error: Failed to parse model3.json: " << WideToUtf8(model3Path.wstring()) << "\n";
      return 3;
    }
    const json& m3 = *model3Opt;
    if (m3.contains("FileReferences") && m3["FileReferences"].is_object()) {
      const auto& refs = m3["FileReferences"];
      if (refs.contains("Moc") && refs["Moc"].is_string()) {
        mocPath = baseDir / fs::path(Utf8ToWide(refs["Moc"].get<std::string>()));
      }
      if (refs.contains("Textures") && refs["Textures"].is_array()) {
        for (const auto& t : refs["Textures"]) {
          if (t.is_string()) {
            texturePaths.push_back(baseDir / fs::path(Utf8ToWide(t.get<std::string>())));
          }
        }
      }
      if (refs.contains("DisplayInfo") && refs["DisplayInfo"].is_string()) {
        cdiPath = baseDir / fs::path(Utf8ToWide(refs["DisplayInfo"].get<std::string>()));
      }
      if (refs.contains("Pose") && refs["Pose"].is_string()) {
        posePath = baseDir / fs::path(Utf8ToWide(refs["Pose"].get<std::string>()));
      }
      if (refs.contains("Physics") && refs["Physics"].is_string()) {
        physicsPath = baseDir / fs::path(Utf8ToWide(refs["Physics"].get<std::string>()));
      }
      if (refs.contains("Expressions") && refs["Expressions"].is_array()) {
        for (const auto& ex : refs["Expressions"]) {
          if (ex.is_object() && ex.contains("File") && ex["File"].is_string()) {
            std::string name = ex.value("Name", "");
            fs::path fp = baseDir / fs::path(Utf8ToWide(ex["File"].get<std::string>()));
            if (name.empty()) name = stripSuffix(WideToUtf8(fp.stem().wstring()), ".exp3");
            expFiles.emplace_back(name, fp);
          }
        }
      }
    }
    if (m3.contains("Groups") && m3["Groups"].is_array()) {
      for (const auto& g : m3["Groups"]) {
        if (!g.is_object()) continue;
        std::string gName = g.value("Name", "");
        if (!g.contains("Ids") || !g["Ids"].is_array()) continue;
        for (const auto& id : g["Ids"]) {
          if (!id.is_string()) continue;
          if (gName == "EyeBlink") eyeBlinkParamIds.push_back(id.get<std::string>());
          if (gName == "LipSync") lipSyncParamIds.push_back(id.get<std::string>());
        }
      }
    }
  }

  // Also scan model folder recursively for VTube Studio / loose *.exp3.json files not listed in model3.json
  {
    std::unordered_set<std::string> seenExpLower;
    auto normLower = [](const fs::path& p) {
      std::error_code ec;
      auto cp = fs::weakly_canonical(p, ec);
      std::string s = WideToUtf8((ec ? p : cp).wstring());
      std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      return s;
    };
    for (const auto& [_, fp] : expFiles) {
      seenExpLower.insert(normLower(fp));
    }
    std::error_code recEc;
    if (fs::is_directory(baseDir, recEc)) {
      std::vector<fs::path> discoveredExp;
      for (auto it = fs::recursive_directory_iterator(baseDir, fs::directory_options::skip_permission_denied, recEc);
           !recEc && it != fs::recursive_directory_iterator(); it.increment(recEc)) {
        if (it.depth() > 3) {
          it.disable_recursion_pending();
          continue;
        }
        if (!it->is_regular_file(recEc)) continue;
        std::string fname = WideToUtf8(it->path().filename().wstring());
        std::string low = fname;
        std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (low.size() > 10 && low.compare(low.size() - 10, 10, ".exp3.json") == 0) {
          discoveredExp.push_back(it->path());
        }
      }
      std::sort(discoveredExp.begin(), discoveredExp.end());
      for (const auto& fp : discoveredExp) {
        const std::string key = normLower(fp);
        if (seenExpLower.insert(key).second) {
          std::string name = stripSuffix(WideToUtf8(fp.stem().wstring()), ".exp3");
          expFiles.emplace_back(name, fp);
        }
      }
    }
  }

  if (mocPath.empty() || !fs::exists(mocPath)) {
    std::cerr << "Error: .moc3 file not found: " << WideToUtf8(mocPath.wstring()) << "\n";
    return 3;
  }

  // 3. Load optional .cdi3.json (human display names for parameters & parts)
  std::unordered_map<std::string, std::string> partDisplayNames;
  std::unordered_map<std::string, std::string> paramDisplayNames;
  if (!cdiPath.empty() && fs::exists(cdiPath)) {
    if (auto cdi = ReadJsonFile(cdiPath)) {
      if (cdi->contains("Parts") && (*cdi)["Parts"].is_array()) {
        for (const auto& item : (*cdi)["Parts"]) {
          if (item.is_object() && item.contains("Id") && item.contains("Name")) {
            partDisplayNames[item["Id"].get<std::string>()] = item["Name"].get<std::string>();
          }
        }
      }
      if (cdi->contains("Parameters") && (*cdi)["Parameters"].is_array()) {
        for (const auto& item : (*cdi)["Parameters"]) {
          if (item.is_object() && item.contains("Id") && item.contains("Name")) {
            paramDisplayNames[item["Id"].get<std::string>()] = item["Name"].get<std::string>();
          }
        }
      }
    }
  }

  // 4. Load optional .pose3.json (mutually exclusive part groups)
  std::unordered_set<std::string> poseMutedParts;
  std::unordered_set<std::string> poseActiveParts;
  if (!posePath.empty() && fs::exists(posePath)) {
    if (auto pose = ReadJsonFile(posePath)) {
      if (pose->contains("Groups") && (*pose)["Groups"].is_array()) {
        for (const auto& grp : (*pose)["Groups"]) {
          if (!grp.is_array()) continue;
          for (size_t gi = 0; gi < grp.size(); ++gi) {
            if (!grp[gi].is_object() || !grp[gi].contains("Id")) continue;
            std::string pid = grp[gi]["Id"].get<std::string>();
            if (gi == 0) {
              poseActiveParts.insert(pid);
              if (grp[gi].contains("Link") && grp[gi]["Link"].is_array()) {
                for (const auto& l : grp[gi]["Link"]) {
                  if (l.is_string()) poseActiveParts.insert(l.get<std::string>());
                }
              }
            } else {
              poseMutedParts.insert(pid);
              if (grp[gi].contains("Link") && grp[gi]["Link"].is_array()) {
                for (const auto& l : grp[gi]["Link"]) {
                  if (l.is_string()) poseMutedParts.insert(l.get<std::string>());
                }
              }
            }
          }
        }
      }
    }
  }

  // 5. Load optional .physics3.json (physics output parameter IDs & groups)
  struct PhysicsGroupInfo {
    std::string id;
    std::vector<std::string> inputParams;
    std::vector<std::string> outputParams;
  };
  std::vector<PhysicsGroupInfo> physicsGroups;
  if (!physicsPath.empty() && fs::exists(physicsPath)) {
    if (auto phy = ReadJsonFile(physicsPath)) {
      if (phy->contains("PhysicsSettings") && (*phy)["PhysicsSettings"].is_array()) {
        for (const auto& ps : (*phy)["PhysicsSettings"]) {
          if (!ps.is_object()) continue;
          PhysicsGroupInfo pg;
          pg.id = ps.value("Id", "");
          if (ps.contains("Input") && ps["Input"].is_array()) {
            for (const auto& in : ps["Input"]) {
              if (in.is_object() && in.contains("Source") && in["Source"].is_object()) {
                std::string sid = in["Source"].value("Id", "");
                if (!sid.empty()) pg.inputParams.push_back(sid);
              }
            }
          }
          if (ps.contains("Output") && ps["Output"].is_array()) {
            for (const auto& out : ps["Output"]) {
              if (out.is_object() && out.contains("Destination") && out["Destination"].is_object()) {
                std::string did = out["Destination"].value("Id", "");
                if (!did.empty()) pg.outputParams.push_back(did);
              }
            }
          }
          if (!pg.outputParams.empty()) physicsGroups.push_back(std::move(pg));
        }
      }
    }
  }

  // 6. Load optional .exp3.json expressions
  json expressionsOut = json::array();
  for (const auto& [expName, expPath] : expFiles) {
    if (!fs::exists(expPath)) continue;
    if (auto ex = ReadJsonFile(expPath)) {
      json item;
      item["name"] = expName;
      item["file"] = WideToUtf8(expPath.filename().wstring());
      item["parameters"] = ex->value("Parameters", json::array());
      expressionsOut.push_back(std::move(item));
    }
  }

  // 7. Read .moc3 binary and initialize selected backend (Zero-DLL native by default, or CubismCore DLL)
  std::ifstream mocStream(mocPath, std::ios::binary | std::ios::ate);
  if (!mocStream) {
    std::cerr << "Error: Cannot open .moc3 file.\n";
    return 4;
  }
  const size_t mocSize = static_cast<size_t>(mocStream.tellg());
  mocStream.seekg(0);
  std::vector<uint8_t> mocBytes(mocSize);
  mocStream.read(reinterpret_cast<char*>(mocBytes.data()), static_cast<std::streamsize>(mocSize));

  std::unique_ptr<IMoc3Backend> backend;
  if (useCubismCore) {
    auto cb = std::make_unique<CubismCoreBackend>();
    if (!cb->Load(*coreDllOpt, mocBytes, err)) {
      std::cerr << "Error: " << err << "\n";
      return 4;
    }
    backend = std::move(cb);
  } else {
    auto nb = std::make_unique<NativeMoc3Backend>();
    if (!nb->Load(mocBytes, err)) {
      std::cerr << "Error: " << err << "\n";
      return 4;
    }
    backend = std::move(nb);
  }
  const unsigned int mocVersion = backend->MocVersion();

  // 8. Load atlas PNG textures via WIC (scope COM objects so they release BEFORE CoUninitialize)
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  std::vector<RgbaImage> textures;
  {
    ComPtr<IWICImagingFactory> wicFactory;
    HRESULT hr = CoCreateInstance(
        CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wicFactory));
    if (FAILED(hr)) {
      std::cerr << "Error: Failed to initialize Windows Imaging Component (WIC).\n";
      CoUninitialize();
      return 5;
    }

    textures.reserve(texturePaths.size());
    for (const auto& tp : texturePaths) {
      RgbaImage img;
      if (!LoadImageWic(wicFactory.Get(), tp, img, err)) {
        std::cerr << "Error: " << err << "\n";
        wicFactory.Reset();
        CoUninitialize();
        return 5;
      }
      textures.push_back(std::move(img));
    }
  }
  CoUninitialize();

  // 9. Read canvas info, parameters, parts, drawables
  csmVector2 rawCanvasSize{0, 0}, rawCanvasOrigin{0, 0};
  float rawPpu = 1.0f;
  backend->ReadCanvasInfo(&rawCanvasSize, &rawCanvasOrigin, &rawPpu);

  const int paramCount = backend->ParameterCount();
  std::vector<float> defaultParams(static_cast<size_t>(paramCount));
  std::vector<float> paramMins(static_cast<size_t>(paramCount));
  std::vector<float> paramMaxs(static_cast<size_t>(paramCount));
  std::unordered_map<std::string, int> paramNameToIdx;
  for (int i = 0; i < paramCount; ++i) {
    defaultParams[static_cast<size_t>(i)] = backend->ParameterDefault(i);
    paramMins[static_cast<size_t>(i)] = backend->ParameterMin(i);
    paramMaxs[static_cast<size_t>(i)] = backend->ParameterMax(i);
    paramNameToIdx[backend->ParameterId(i)] = i;
  }

  const int partCount = backend->PartCount();

  // Initialize default pose part opacities (respecting .pose3.json mutual exclusion!)
  backend->Update();
  const float* initPartOps = backend->PartOpacities();
  std::vector<float> defaultPartOpacities(static_cast<size_t>(partCount), 1.0f);
  if (initPartOps && partCount > 0) {
    std::memcpy(defaultPartOpacities.data(), initPartOps, static_cast<size_t>(partCount) * sizeof(float));
  }
  std::vector<bool> partMutedByPose(static_cast<size_t>(partCount), false);

  for (int i = 0; i < partCount; ++i) {
    std::string pid = backend->PartId(i);
    if (poseActiveParts.count(pid)) {
      defaultPartOpacities[static_cast<size_t>(i)] = 1.0f;
    } else if (poseMutedParts.count(pid)) {
      defaultPartOpacities[static_cast<size_t>(i)] = 0.0f;
      partMutedByPose[static_cast<size_t>(i)] = true;
    }
  }
  // Propagate pose-muted flag down child parts
  for (int i = 0; i < partCount; ++i) {
    int cur = backend->PartParentIndex(i);
    int guard = 0;
    while (cur >= 0 && cur < partCount && guard++ < 64) {
      if (partMutedByPose[static_cast<size_t>(cur)]) {
        partMutedByPose[static_cast<size_t>(i)] = true;
        break;
      }
      cur = backend->PartParentIndex(cur);
    }
  }

  ApplyDefaultsAndPose(*backend, defaultParams, defaultPartOpacities);

  const int drawableCount = backend->DrawableCount();

  // Capture baseline default-pose stats
  std::vector<DrawableGeometryStats> baseStats(static_cast<size_t>(drawableCount));
  std::vector<int> baseDrawOrders(static_cast<size_t>(drawableCount), 0);
  std::vector<int> baseRenderOrders(static_cast<size_t>(drawableCount), 0);
  std::vector<csmVector4> baseMulColors(static_cast<size_t>(drawableCount), {1, 1, 1, 1});
  std::vector<csmVector4> baseScrColors(static_cast<size_t>(drawableCount), {0, 0, 0, 0});

  for (int i = 0; i < drawableCount; ++i) {
    baseDrawOrders[static_cast<size_t>(i)] = backend->DrawableDrawOrder(i);
    baseRenderOrders[static_cast<size_t>(i)] = backend->DrawableRenderOrder(i);
    baseMulColors[static_cast<size_t>(i)] = backend->DrawableMultiplyColor(i);
    baseScrColors[static_cast<size_t>(i)] = backend->DrawableScreenColor(i);
    baseStats[static_cast<size_t>(i)] =
        CaptureDrawableStats(*backend, i, rawCanvasOrigin.X, rawCanvasOrigin.Y, rawPpu);
  }

  // 10. Build probe suite (standard Cubism params + EyeBlink/LipSync groups + physics3 output groups)
  auto findParam = [&](const std::vector<std::string>& names) -> int {
    for (const auto& n : names) {
      auto it = paramNameToIdx.find(n);
      if (it != paramNameToIdx.end()) return it->second;
    }
    return -1;
  };

  std::vector<ProbeDef> probes;
  auto addSingleProbe = [&](const std::string& key, int pIdx, bool useMax) {
    if (pIdx < 0 || pIdx >= paramCount) return;
    float target = useMax ? paramMaxs[pIdx] : paramMins[pIdx];
    if (std::fabs(target - defaultParams[pIdx]) < 1e-4f) {
      target = useMax ? paramMins[pIdx] : paramMaxs[pIdx];
    }
    probes.push_back({key, {{pIdx, target}}});
  };

  const int pAngleX = findParam({"ParamAngleX", "PARAM_ANGLE_X"});
  const int pAngleY = findParam({"ParamAngleY", "PARAM_ANGLE_Y"});
  const int pAngleZ = findParam({"ParamAngleZ", "PARAM_ANGLE_Z"});
  const int pEyeLOpen = !eyeBlinkParamIds.empty()
                            ? findParam({eyeBlinkParamIds[0], "ParamEyeLOpen", "PARAM_EYE_L_OPEN"})
                            : findParam({"ParamEyeLOpen", "PARAM_EYE_L_OPEN"});
  const int pEyeROpen = eyeBlinkParamIds.size() >= 2
                            ? findParam({eyeBlinkParamIds[1], "ParamEyeROpen", "PARAM_EYE_R_OPEN"})
                            : findParam({"ParamEyeROpen", "PARAM_EYE_R_OPEN"});
  const int pEyeLSmile = findParam({"ParamEyeLSmile", "PARAM_EYE_L_SMILE"});
  const int pEyeRSmile = findParam({"ParamEyeRSmile", "PARAM_EYE_R_SMILE"});
  const int pEyeBallX = findParam({"ParamEyeBallX", "PARAM_EYE_BALL_X"});
  const int pEyeBallY = findParam({"ParamEyeBallY", "PARAM_EYE_BALL_Y"});
  const int pBrowLY = findParam({"ParamBrowLY", "PARAM_BROW_L_Y"});
  const int pBrowRY = findParam({"ParamBrowRY", "PARAM_BROW_R_Y"});
  const int pMouthOpen = !lipSyncParamIds.empty()
                             ? findParam({lipSyncParamIds[0], "ParamMouthOpenY", "PARAM_MOUTH_OPEN_Y"})
                             : findParam({"ParamMouthOpenY", "PARAM_MOUTH_OPEN_Y"});
  const int pMouthForm = findParam({"ParamMouthForm", "PARAM_MOUTH_FORM"});
  const int pCheek = findParam({"ParamCheek", "PARAM_CHEEK"});
  const int pBodyX = findParam({"ParamBodyAngleX", "PARAM_BODY_ANGLE_X"});
  const int pBodyZ = findParam({"ParamBodyAngleZ", "PARAM_BODY_ANGLE_Z"});
  const int pBreath = findParam({"ParamBreath", "PARAM_BREATH"});
  const int pHairFront = findParam({"ParamHairFront", "PARAM_HAIR_FRONT"});
  const int pHairSide = findParam({"ParamHairSide", "PARAM_HAIR_SIDE"});
  const int pHairBack = findParam({"ParamHairBack", "PARAM_HAIR_BACK"});
  const int pBustY = findParam({"ParamBustY", "PARAM_BUST_Y"});
  const int pBustX = findParam({"ParamBustX", "PARAM_BUST_X"});

  addSingleProbe("angleX_pos", pAngleX, true);
  addSingleProbe("angleX_neg", pAngleX, false);
  addSingleProbe("angleY_pos", pAngleY, true);
  addSingleProbe("angleY_neg", pAngleY, false);
  addSingleProbe("angleZ_pos", pAngleZ, true);
  addSingleProbe("eyeL_close", pEyeLOpen, false);
  addSingleProbe("eyeR_close", pEyeROpen, false);
  addSingleProbe("eyeL_smile", pEyeLSmile, true);
  addSingleProbe("eyeR_smile", pEyeRSmile, true);
  addSingleProbe("eyeball_x", pEyeBallX, true);
  addSingleProbe("eyeball_y", pEyeBallY, true);
  addSingleProbe("browL_y", pBrowLY, true);
  addSingleProbe("browR_y", pBrowRY, true);
  addSingleProbe("mouth_open", pMouthOpen, true);
  addSingleProbe("mouth_form_pos", pMouthForm, true);
  addSingleProbe("mouth_form_neg", pMouthForm, false);
  addSingleProbe("cheek", pCheek, true);
  addSingleProbe("bodyX_pos", pBodyX, true);
  addSingleProbe("bodyZ_pos", pBodyZ, true);
  addSingleProbe("breath", pBreath, true);
  addSingleProbe("hair_front", pHairFront, true);
  addSingleProbe("hair_side", pHairSide, true);
  addSingleProbe("hair_back", pHairBack, true);
  addSingleProbe("bust_y", pBustY, true);
  addSingleProbe("bust_x", pBustX, true);

  // Add one probe per physics3.json PhysicsSettings group so we know which drawables are physics-driven!
  for (size_t gi = 0; gi < physicsGroups.size(); ++gi) {
    ProbeDef pd;
    pd.key = "phys_" + physicsGroups[gi].id;
    for (const auto& outParam : physicsGroups[gi].outputParams) {
      auto it = paramNameToIdx.find(outParam);
      if (it == paramNameToIdx.end()) continue;
      int idx = it->second;
      float target = paramMaxs[idx];
      if (std::fabs(target - defaultParams[idx]) < 1e-4f) target = paramMins[idx];
      pd.overrides.emplace_back(idx, target);
    }
    if (!pd.overrides.empty()) probes.push_back(std::move(pd));
  }

  // Per-drawable probe metrics & capture-pose selection
  struct ProbeDelta {
    float rmsDisp = 0.0f;
    float maxDisp = 0.0f;
    float dx = 0.0f;
    float dy = 0.0f;
    float opacity = 0.0f;
    float heightRatio = 1.0f;
    float areaRatio = 1.0f;
  };
  std::vector<std::map<std::string, ProbeDelta>> probeResults(static_cast<size_t>(drawableCount));
  std::vector<std::pair<csmVector2, csmVector2>> angleZVertexPairs;

  // Track best non-default pose to rasterize hidden/collapsed drawables
  std::vector<std::string> capturePoseKey(static_cast<size_t>(drawableCount), "default");
  std::vector<float> capturePoseScore(static_cast<size_t>(drawableCount), 0.0f);

  for (int i = 0; i < drawableCount; ++i) {
    if (baseStats[i].opacity >= 0.05f) {
      capturePoseScore[i] = baseStats[i].opacity * std::max(1.0f, baseStats[i].area);
    }
  }

  for (const auto& pr : probes) {
    ApplyDefaultsAndPose(*backend, defaultParams, defaultPartOpacities);
    float* pVals = backend->ParameterValues();
    for (const auto& [pIdx, val] : pr.overrides) {
      if (pVals) pVals[pIdx] = val;
    }
    backend->ResetDynamicFlags();
    backend->Update();

    for (int i = 0; i < drawableCount; ++i) {
      const auto st = CaptureDrawableStats(*backend, i, rawCanvasOrigin.X, rawCanvasOrigin.Y, rawPpu);
      const auto& base = baseStats[i];

      ProbeDelta pd;
      pd.opacity = st.opacity;
      pd.dx = st.cx - base.cx;
      pd.dy = st.cy - base.cy;
      pd.heightRatio = base.height > 0.5f ? (st.height / base.height) : (st.height > 0.5f ? 10.0f : 1.0f);
      pd.areaRatio = base.area > 1.0f ? (st.area / base.area) : (st.area > 1.0f ? 10.0f : 1.0f);

      const size_t n = std::min(st.verts.size(), base.verts.size());
      if (n > 0) {
        double sumSq = 0.0;
        float maxD = 0.0f;
        for (size_t v = 0; v < n; ++v) {
          const float vx = st.verts[v].X - base.verts[v].X;
          const float vy = st.verts[v].Y - base.verts[v].Y;
          const float d2 = vx * vx + vy * vy;
          sumSq += d2;
          const float d = std::sqrt(d2);
          if (d > maxD) maxD = d;
        }
        pd.rmsDisp = static_cast<float>(std::sqrt(sumSq / static_cast<double>(n)));
        pd.maxDisp = maxD;
      }

      // Only persist probes with meaningful signal to keep extract.json compact
      if (pd.rmsDisp > 0.15f || std::fabs(pd.opacity - base.opacity) > 0.02f ||
          std::fabs(pd.heightRatio - 1.0f) > 0.12f) {
        probeResults[i][pr.key] = pd;
      }

      // Collect rigid vertex pairs under ParamAngleZ for empirical headPivot estimation
      const float minAngleZDisp = std::max(1.0f, rawCanvasSize.Y * 0.002f);
      if (pr.key == "angleZ_pos" && base.visible && pd.rmsDisp > minAngleZDisp) {
        const size_t step = std::max<size_t>(1, n / 12);
        for (size_t v = 0; v < n; v += step) {
          angleZVertexPairs.emplace_back(base.verts[v], st.verts[v]);
        }
      }

      // Check if this probe reveals a hidden or collapsed-at-rest drawable (closed eyes, open mouth, blush)
      const bool isFeatureRevealProbe =
          (pr.key == "mouth_open" || pr.key == "eyeL_close" || pr.key == "eyeR_close" ||
           pr.key == "eyeL_smile" || pr.key == "eyeR_smile" || pr.key == "cheek");
      if (isFeatureRevealProbe && st.opacity >= 0.15f) {
        const bool wasHidden = base.opacity < 0.05f;
        const bool wasMouthSquashed =
            (pr.key == "mouth_open" && pd.heightRatio >= 1.50f && pd.areaRatio >= 1.90f &&
             base.height < std::max(30.0f, rawCanvasSize.Y * 0.030f) &&
             st.height >= std::max(4.0f, rawCanvasSize.Y * 0.004f));
        if (wasHidden || wasMouthSquashed) {
          const float score = st.opacity * std::max(1.0f, st.area) * (wasMouthSquashed ? 2.5f : 1.0f);
          if (score > capturePoseScore[i]) {
            capturePoseScore[i] = score;
            capturePoseKey[i] = pr.key;
          }
        }
      }
    }
  }

  // Restore default pose before canvas bounds & rasterization
  ApplyDefaultsAndPose(*backend, defaultParams, defaultPartOpacities);

  // 11. Compute tight visible bounds & output canvas mapping
  float visMinX = std::numeric_limits<float>::infinity();
  float visMinY = std::numeric_limits<float>::infinity();
  float visMaxX = -std::numeric_limits<float>::infinity();
  float visMaxY = -std::numeric_limits<float>::infinity();

  for (int i = 0; i < drawableCount; ++i) {
    int pPart = backend->DrawableParentPartIndex(i);
    if (pPart >= 0 && pPart < partCount && partMutedByPose[static_cast<size_t>(pPart)]) continue;
    if (!baseStats[i].visible || baseStats[i].verts.empty()) continue;
    if (baseStats[i].minX < visMinX) visMinX = baseStats[i].minX;
    if (baseStats[i].minY < visMinY) visMinY = baseStats[i].minY;
    if (baseStats[i].maxX > visMaxX) visMaxX = baseStats[i].maxX;
    if (baseStats[i].maxY > visMaxY) visMaxY = baseStats[i].maxY;
  }

  if (!std::isfinite(visMinX) || visMaxX <= visMinX || visMaxY <= visMinY) {
    visMinX = 0.0f;
    visMinY = 0.0f;
    visMaxX = std::max(100.0f, rawCanvasSize.X);
    visMaxY = std::max(100.0f, rawCanvasSize.Y);
  }

  int outW = 0, outH = 0;
  float outScale = 1.0f, outOffsetX = 0.0f, outOffsetY = 0.0f;

  if (nativeCanvas) {
    const float rawW = std::max(64.0f, rawCanvasSize.X);
    const float rawH = std::max(64.0f, rawCanvasSize.Y);
    const float clampScale = std::min(1.0f, 4096.0f / std::max(rawW, rawH));
    outScale = clampScale;
    outOffsetX = 0.0f;
    outOffsetY = 0.0f;
    outW = std::max(64, static_cast<int>(std::lround(rawW * clampScale)));
    outH = std::max(64, static_cast<int>(std::lround(rawH * clampScale)));
  } else {
    const float spanW = visMaxX - visMinX;
    const float spanH = visMaxY - visMinY;
    const float padX = spanW * 0.05f;
    const float padY = spanH * 0.04f;
    const float cropW = spanW + padX * 2.0f;
    const float cropH = spanH + padY * 2.0f;
    outH = targetHeight;
    outScale = static_cast<float>(outH) / std::max(1.0f, cropH);
    outW = std::max(256, static_cast<int>(std::lround(cropW * outScale)));
    // Keep even dimensions for clean encoder/texture alignment
    outW = (outW + 1) & ~1;
    outH = (outH + 1) & ~1;
    // Center crop horizontally in outW
    const float extraW = (static_cast<float>(outW) / outScale) - cropW;
    outOffsetX = (visMinX - padX) - extraW * 0.5f;
    outOffsetY = visMinY - padY;
  }

  // Build map from pose key -> ProbeDef for fast pose switching during rasterization
  std::unordered_map<std::string, const ProbeDef*> probeByKey;
  for (const auto& pr : probes) probeByKey[pr.key] = &pr;

  // Group drawables by capturePoseKey so we only call csmUpdateModel() once per pose!
  std::map<std::string, std::vector<int>> drawablesByPose;
  for (int i = 0; i < drawableCount; ++i) {
    drawablesByPose[capturePoseKey[i]].push_back(i);
  }

  // 12. Create output directories & rasterize all drawables
  std::error_code ec;
  fs::create_directories(outDir / L"layers", ec);

  std::vector<RasterResult> rasterized(static_cast<size_t>(drawableCount));
  std::vector<bool> wasExtracted(static_cast<size_t>(drawableCount), false);

  for (const auto& [poseKey, indicesList] : drawablesByPose) {
    ApplyDefaultsAndPose(*backend, defaultParams, defaultPartOpacities);
    if (poseKey != "default") {
      auto it = probeByKey.find(poseKey);
      if (it != probeByKey.end()) {
        float* pVals = backend->ParameterValues();
        for (const auto& [pIdx, val] : it->second->overrides) {
          if (pVals) pVals[pIdx] = val;
        }
        backend->ResetDynamicFlags();
        backend->Update();
      }
    }

    for (int dIdx : indicesList) {
      int pPart = backend->DrawableParentPartIndex(dIdx);
      const bool mutedByPose =
          (pPart >= 0 && pPart < partCount && partMutedByPose[static_cast<size_t>(pPart)]);
      const bool invisibleInPose =
          (backend->DrawableOpacity(dIdx) < 0.01f && baseStats[static_cast<size_t>(dIdx)].opacity < 0.01f);

      if ((mutedByPose || invisibleInPose) && !includeHidden) {
        continue;
      }

      const int texIdx = backend->DrawableTextureIndex(dIdx);
      if (texIdx < 0 || texIdx >= static_cast<int>(textures.size())) continue;

      RasterResult rr = RasterizeDrawable(
          backend->DrawableVertexPositions(dIdx),
          backend->DrawableVertexUvs(dIdx),
          backend->DrawableVertexCount(dIdx),
          backend->DrawableIndices(dIdx),
          backend->DrawableIndexCount(dIdx),
          textures[static_cast<size_t>(texIdx)],
          baseMulColors[static_cast<size_t>(dIdx)],
          baseScrColors[static_cast<size_t>(dIdx)],
          rawCanvasOrigin.X,
          rawCanvasOrigin.Y,
          rawPpu,
          outScale,
          outOffsetX,
          outOffsetY,
          outW,
          outH);

      if (rr.width > 0 && rr.height > 0) {
        const std::string relRgba = "layers/d_" + std::to_string(dIdx) + ".rgba";
        std::ofstream ofs(outDir / fs::path(Utf8ToWide(relRgba)), std::ios::binary);
        if (ofs) {
          ofs.write(reinterpret_cast<const char*>(rr.rgba.data()),
                    static_cast<std::streamsize>(rr.rgba.size()));
          wasExtracted[dIdx] = true;
          rr.rgba.clear();
          rr.rgba.shrink_to_fit();
          rasterized[dIdx] = std::move(rr);
        }
      }
    }
  }

  // 13. Build extract.json with complete metadata, probes, and canvas-space head pivot estimate
  auto mapX = [&](float rawX) { return (rawX - outOffsetX) * outScale; };
  auto mapY = [&](float rawY) { return (rawY - outOffsetY) * outScale; };

  json outJson;
  outJson["schemaVersion"] = 1;
  outJson["backend"] = backend->BackendName();
  outJson["cubismCoreVersion"] = backend->CoreVersion();
  outJson["mocVersion"] = mocVersion;
  outJson["modelName"] = modelBaseName;
  outJson["inputPath"] = WideToUtf8(inputPath.wstring());
  outJson["mocPath"] = WideToUtf8(mocPath.wstring());
  outJson["rawCanvas"] = {
      {"width", rawCanvasSize.X},
      {"height", rawCanvasSize.Y},
      {"originX", rawCanvasOrigin.X},
      {"originY", rawCanvasOrigin.Y},
      {"pixelsPerUnit", rawPpu},
  };
  outJson["outputCanvas"] = {
      {"width", outW},
      {"height", outH},
      {"scale", outScale},
      {"offsetX", outOffsetX},
      {"offsetY", outOffsetY},
  };

  if (auto rotCenter = EstimateRotationCenter(angleZVertexPairs)) {
    outJson["estimatedHeadPivot"] = {mapX(rotCenter->first), mapY(rotCenter->second)};
  } else {
    outJson["estimatedHeadPivot"] = nullptr;
  }

  outJson["groups"] = {
      {"eyeBlink", eyeBlinkParamIds},
      {"lipSync", lipSyncParamIds},
  };

  // Parameters
  json paramsJson = json::array();
  for (int i = 0; i < paramCount; ++i) {
    std::string pid = backend->ParameterId(i);
    paramsJson.push_back({
        {"id", pid},
        {"displayName", paramDisplayNames.count(pid) ? paramDisplayNames[pid] : ""},
        {"min", paramMins[static_cast<size_t>(i)]},
        {"max", paramMaxs[static_cast<size_t>(i)]},
        {"defaultValue", defaultParams[static_cast<size_t>(i)]},
    });
  }
  outJson["parameters"] = std::move(paramsJson);

  // Parts hierarchy
  json partsJson = json::array();
  for (int i = 0; i < partCount; ++i) {
    std::string pid = backend->PartId(i);
    partsJson.push_back({
        {"index", i},
        {"id", pid},
        {"displayName", partDisplayNames.count(pid) ? partDisplayNames[pid] : ""},
        {"parentIndex", backend->PartParentIndex(i)},
        {"defaultOpacity", defaultPartOpacities[static_cast<size_t>(i)]},
        {"mutedByPose", partMutedByPose[static_cast<size_t>(i)]},
    });
  }
  outJson["parts"] = std::move(partsJson);

  // Physics groups
  json phyJson = json::array();
  for (const auto& pg : physicsGroups) {
    phyJson.push_back({
        {"id", pg.id},
        {"inputParams", pg.inputParams},
        {"outputParams", pg.outputParams},
    });
  }
  outJson["physicsGroups"] = std::move(phyJson);
  outJson["expressions"] = std::move(expressionsOut);

  // Drawables
  json drawablesJson = json::array();
  int extractedCount = 0;
  for (int i = 0; i < drawableCount; ++i) {
    const int pPart = backend->DrawableParentPartIndex(i);
    std::string parentPartId = (pPart >= 0 && pPart < partCount) ? std::string(backend->PartId(pPart)) : "";
    std::string parentPartName =
        partDisplayNames.count(parentPartId) ? partDisplayNames[parentPartId] : "";

    // Also build ancestor part chain (e.g. ["PartEye", "PartFace", "PartCore"])
    json ancestorIds = json::array();
    json ancestorNames = json::array();
    if (pPart >= 0 && pPart < partCount) {
      int cur = pPart;
      int guard = 0;
      while (cur >= 0 && cur < partCount && guard++ < 32) {
        std::string cid = backend->PartId(cur);
        ancestorIds.push_back(cid);
        if (partDisplayNames.count(cid)) ancestorNames.push_back(partDisplayNames[cid]);
        cur = backend->PartParentIndex(cur);
      }
    }

    json maskList = json::array();
    const int mc = backend->DrawableMaskCount(i);
    const int* maskArr = backend->DrawableMasks(i);
    if (mc > 0 && maskArr) {
      for (int m = 0; m < mc; ++m) {
        int mIdx = maskArr[m];
        if (mIdx >= 0 && mIdx < drawableCount) {
          maskList.push_back(backend->DrawableId(mIdx));
        }
      }
    }

    json probesObj = json::object();
    for (const auto& [k, pd] : probeResults[static_cast<size_t>(i)]) {
      probesObj[k] = {
          {"rmsDisp", pd.rmsDisp * outScale},
          {"maxDisp", pd.maxDisp * outScale},
          {"dx", pd.dx * outScale},
          {"dy", pd.dy * outScale},
          {"opacity", pd.opacity},
          {"heightRatio", pd.heightRatio},
          {"areaRatio", pd.areaRatio},
      };
    }

    const int blendRaw = backend->DrawableBlendMode(i);
    const unsigned char cFlag = backend->DrawableConstantFlag(i);
    const std::string blendMode = CubismBlendModeToLangRig(blendRaw, cFlag);

    json dj;
    dj["index"] = i;
    dj["id"] = backend->DrawableId(i);
    dj["parentPartId"] = parentPartId;
    dj["parentPartName"] = parentPartName;
    dj["ancestorPartIds"] = std::move(ancestorIds);
    dj["ancestorPartNames"] = std::move(ancestorNames);
    dj["mutedByPose"] =
        (pPart >= 0 && pPart < partCount) ? static_cast<bool>(partMutedByPose[static_cast<size_t>(pPart)]) : false;
    dj["textureIndex"] = backend->DrawableTextureIndex(i);
    dj["drawOrder"] = baseDrawOrders[static_cast<size_t>(i)];
    dj["renderOrder"] = baseRenderOrders[static_cast<size_t>(i)];
    dj["defaultOpacity"] = baseStats[static_cast<size_t>(i)].opacity;
    dj["defaultVisible"] = baseStats[static_cast<size_t>(i)].visible;
    dj["blendMode"] = blendMode;
    dj["invertedMask"] = (cFlag & kCsmIsInvertedMask) != 0;
    dj["doubleSided"] = (cFlag & kCsmIsDoubleSided) != 0;
    dj["masks"] = std::move(maskList);
    dj["capturePose"] = capturePoseKey[static_cast<size_t>(i)];
    dj["extracted"] = static_cast<bool>(wasExtracted[static_cast<size_t>(i)]);
    dj["baseCenter"] = {mapX(baseStats[static_cast<size_t>(i)].cx), mapY(baseStats[static_cast<size_t>(i)].cy)};
    if (wasExtracted[static_cast<size_t>(i)]) {
      extractedCount++;
      dj["rgbaFile"] = "layers/d_" + std::to_string(i) + ".rgba";
      dj["bounds"] = {
          {"x", rasterized[static_cast<size_t>(i)].left},
          {"y", rasterized[static_cast<size_t>(i)].top},
          {"w", rasterized[static_cast<size_t>(i)].width},
          {"h", rasterized[static_cast<size_t>(i)].height},
      };
    } else {
      dj["rgbaFile"] = nullptr;
      dj["bounds"] = nullptr;
    }
    dj["probes"] = std::move(probesObj);
    drawablesJson.push_back(std::move(dj));
  }
  outJson["drawables"] = std::move(drawablesJson);
  outJson["stats"] = {
      {"totalDrawables", drawableCount},
      {"extractedDrawables", extractedCount},
      {"totalParts", partCount},
      {"totalParameters", paramCount},
      {"textureCount", static_cast<int>(textures.size())},
  };

  const fs::path extractJsonPath = outDir / L"extract.json";
  std::ofstream jOut(extractJsonPath, std::ios::binary);
  if (!jOut) {
    std::cerr << "Error: Failed to write extract.json.\n";
    return 6;
  }
  jOut << outJson.dump(2) << "\n";
  jOut.close();

  // Print concise JSON summary to stdout for Node importer
  json summary = {
      {"ok", true},
      {"backend", backend->BackendName()},
      {"extractJson", WideToUtf8(extractJsonPath.wstring())},
      {"outWidth", outW},
      {"outHeight", outH},
      {"totalDrawables", drawableCount},
      {"extractedDrawables", extractedCount},
      {"textures", static_cast<int>(textures.size())},
      {"mocVersion", mocVersion},
  };
  std::cout << summary.dump() << "\n";
  return 0;
}
