#include "langrig_engine.hpp"
#include "moc3_writer.hpp"

#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <numeric>
#include <set>
#include <unordered_map>

namespace langrig {

namespace {

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

struct StraightRgbaImage {
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint8_t> rgba;  // straight RGBA8
};

bool DecodeStraightRgbaWic(
    IWICImagingFactory* factory,
    const fs::path& filePath,
    StraightRgbaImage& out) {
  out = {};
  if (!factory) return false;
  std::error_code ec;
  if (!fs::is_regular_file(filePath, ec)) return false;

  ComPtr<IWICBitmapDecoder> decoder;
  if (FAILED(factory->CreateDecoderFromFilename(
          filePath.wstring().c_str(), nullptr, GENERIC_READ,
          WICDecodeMetadataCacheOnDemand, &decoder)) || !decoder) {
    return false;
  }
  ComPtr<IWICBitmapFrameDecode> frame;
  if (FAILED(decoder->GetFrame(0, &frame)) || !frame) return false;
  UINT w = 0, h = 0;
  if (FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0) return false;

  ComPtr<IWICFormatConverter> conv;
  if (FAILED(factory->CreateFormatConverter(&conv)) || !conv) return false;
  if (FAILED(conv->Initialize(
          frame.Get(), GUID_WICPixelFormat32bppRGBA,
          WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
    return false;
  }

  out.width = w;
  out.height = h;
  out.rgba.resize(static_cast<size_t>(w) * h * 4);
  if (FAILED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(out.rgba.size()), out.rgba.data()))) {
    out = {};
    return false;
  }
  return true;
}

StraightRgbaImage DownscaleStraightRgba(const StraightRgbaImage& src, uint32_t dstW, uint32_t dstH) {
  StraightRgbaImage out;
  out.width = std::max(1u, dstW);
  out.height = std::max(1u, dstH);
  out.rgba.resize(static_cast<size_t>(out.width) * out.height * 4, 0);
  const float sx = static_cast<float>(src.width) / static_cast<float>(out.width);
  const float sy = static_cast<float>(src.height) / static_cast<float>(out.height);
  for (uint32_t y = 0; y < out.height; ++y) {
    const float fy = (static_cast<float>(y) + 0.5f) * sy - 0.5f;
    const int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, static_cast<int>(src.height) - 1);
    const int y1 = std::min(y0 + 1, static_cast<int>(src.height) - 1);
    const float wy = std::clamp(fy - static_cast<float>(y0), 0.0f, 1.0f);
    for (uint32_t x = 0; x < out.width; ++x) {
      const float fx = (static_cast<float>(x) + 0.5f) * sx - 0.5f;
      const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, static_cast<int>(src.width) - 1);
      const int x1 = std::min(x0 + 1, static_cast<int>(src.width) - 1);
      const float wx = std::clamp(fx - static_cast<float>(x0), 0.0f, 1.0f);

      const uint8_t* p00 = src.rgba.data() + (static_cast<size_t>(y0) * src.width + x0) * 4;
      const uint8_t* p10 = src.rgba.data() + (static_cast<size_t>(y0) * src.width + x1) * 4;
      const uint8_t* p01 = src.rgba.data() + (static_cast<size_t>(y1) * src.width + x0) * 4;
      const uint8_t* p11 = src.rgba.data() + (static_cast<size_t>(y1) * src.width + x1) * 4;
      const float w00 = (1.0f - wx) * (1.0f - wy);
      const float w10 = wx * (1.0f - wy);
      const float w01 = (1.0f - wx) * wy;
      const float w11 = wx * wy;

      // Premultiplied bilinear filter to prevent transparent-black border bleed
      const float a00 = p00[3] / 255.0f, a10 = p10[3] / 255.0f;
      const float a01 = p01[3] / 255.0f, a11 = p11[3] / 255.0f;
      const float a = w00 * a00 + w10 * a10 + w01 * a01 + w11 * a11;
      uint8_t* dst = out.rgba.data() + (static_cast<size_t>(y) * out.width + x) * 4;
      if (a <= 1e-5f) {
        dst[0] = dst[1] = dst[2] = dst[3] = 0;
      } else {
        for (int c = 0; c < 3; ++c) {
          const float pr = w00 * p00[c] * a00 + w10 * p10[c] * a10 +
                           w01 * p01[c] * a01 + w11 * p11[c] * a11;
          dst[c] = static_cast<uint8_t>(std::clamp(std::lround(pr / a), 0l, 255l));
        }
        dst[3] = static_cast<uint8_t>(std::clamp(std::lround(a * 255.0f), 0l, 255l));
      }
    }
  }
  return out;
}

struct PackedAtlasRect {
  int page = 0;
  uint32_t x = 0;
  uint32_t y = 0;
  uint32_t w = 0;
  uint32_t h = 0;
};

struct AtlasPage {
  uint32_t size = 2048;
  uint32_t curX = 0;
  uint32_t curY = 0;
  uint32_t rowH = 0;
  std::vector<uint8_t> rgba;
};

void BlitWithExtrusion(
    AtlasPage& page,
    const StraightRgbaImage& img,
    uint32_t dstX,
    uint32_t dstY) {
  const uint32_t aw = page.size;
  auto putPx = [&](int x, int y, const uint8_t* px) {
    if (x < 0 || y < 0 || x >= static_cast<int>(aw) || y >= static_cast<int>(aw)) return;
    std::memcpy(page.rgba.data() + (static_cast<size_t>(y) * aw + x) * 4, px, 4);
  };
  for (uint32_t y = 0; y < img.height; ++y) {
    const uint8_t* srcRow = img.rgba.data() + static_cast<size_t>(y) * img.width * 4;
    uint8_t* dstRow = page.rgba.data() + (static_cast<size_t>(dstY + y) * aw + dstX) * 4;
    std::memcpy(dstRow, srcRow, static_cast<size_t>(img.width) * 4);
    // 1px left/right edge extrusion to eliminate bilinear atlas seam halos
    putPx(static_cast<int>(dstX) - 1, static_cast<int>(dstY + y), srcRow);
    putPx(static_cast<int>(dstX + img.width), static_cast<int>(dstY + y), srcRow + (img.width - 1) * 4);
  }
  // 1px top/bottom edge extrusion
  for (uint32_t x = 0; x < img.width; ++x) {
    putPx(static_cast<int>(dstX + x), static_cast<int>(dstY) - 1, img.rgba.data() + x * 4);
    putPx(static_cast<int>(dstX + x), static_cast<int>(dstY + img.height),
          img.rgba.data() + (static_cast<size_t>(img.height - 1) * img.width + x) * 4);
  }
}

// Solve small symmetric positive-definite system (N x N, N <= 25) via Gaussian elimination with partial pivoting
bool SolveLinearSystem(int n, std::vector<double> A, std::vector<double> b, std::vector<double>& x) {
  x.assign(static_cast<size_t>(n), 0.0);
  for (int col = 0; col < n; ++col) {
    int pivot = col;
    double maxAbs = std::fabs(A[static_cast<size_t>(col * n + col)]);
    for (int r = col + 1; r < n; ++r) {
      const double v = std::fabs(A[static_cast<size_t>(r * n + col)]);
      if (v > maxAbs) {
        maxAbs = v;
        pivot = r;
      }
    }
    if (maxAbs < 1e-12) return false;
    if (pivot != col) {
      for (int c = col; c < n; ++c) {
        std::swap(A[static_cast<size_t>(col * n + c)], A[static_cast<size_t>(pivot * n + c)]);
      }
      std::swap(b[static_cast<size_t>(col)], b[static_cast<size_t>(pivot)]);
    }
    const double diag = A[static_cast<size_t>(col * n + col)];
    for (int r = col + 1; r < n; ++r) {
      const double f = A[static_cast<size_t>(r * n + col)] / diag;
      if (std::fabs(f) < 1e-15) continue;
      for (int c = col; c < n; ++c) {
        A[static_cast<size_t>(r * n + c)] -= f * A[static_cast<size_t>(col * n + c)];
      }
      b[static_cast<size_t>(r)] -= f * b[static_cast<size_t>(col)];
    }
  }
  for (int r = n - 1; r >= 0; --r) {
    double s = b[static_cast<size_t>(r)];
    for (int c = r + 1; c < n; ++c) {
      s -= A[static_cast<size_t>(r * n + c)] * x[static_cast<size_t>(c)];
    }
    x[static_cast<size_t>(r)] = s / A[static_cast<size_t>(r * n + r)];
  }
  return true;
}

// Fits a (rows+1)*(cols+1) WarpDeformer displacement grid to sample vertices (u,v) -> (dx,dy)
// using exact piecewise bilinear hat basis + Laplacian smoothness regularization for crisp margin extrapolation.
std::vector<moc3_native::Vec2> FitWarpDisplacements(
    int rows,
    int cols,
    const std::vector<moc3_native::Vec2>& sampleUv,
    const std::vector<moc3_native::Vec2>& sampleDelta) {
  const int stride = cols + 1;
  const int nCtrl = (rows + 1) * stride;
  std::vector<moc3_native::Vec2> result(static_cast<size_t>(nCtrl), {0.0f, 0.0f});
  if (sampleUv.empty() || sampleUv.size() != sampleDelta.size()) return result;

  double meanDx = 0.0, meanDy = 0.0;
  for (const auto& d : sampleDelta) {
    meanDx += d.X;
    meanDy += d.Y;
  }
  meanDx /= static_cast<double>(sampleDelta.size());
  meanDy /= static_cast<double>(sampleDelta.size());

  std::vector<double> M(static_cast<size_t>(nCtrl * nCtrl), 0.0);
  std::vector<double> rhsX(static_cast<size_t>(nCtrl), 0.0);
  std::vector<double> rhsY(static_cast<size_t>(nCtrl), 0.0);

  for (size_t i = 0; i < sampleUv.size(); ++i) {
    const float u = std::clamp(sampleUv[i].X, 0.0f, 1.0f) * static_cast<float>(cols);
    const float v = std::clamp(sampleUv[i].Y, 0.0f, 1.0f) * static_cast<float>(rows);
    const int ci = std::clamp(static_cast<int>(std::floor(u)), 0, cols - 1);
    const int ri = std::clamp(static_cast<int>(std::floor(v)), 0, rows - 1);
    const double fu = static_cast<double>(u - static_cast<float>(ci));
    const double fv = static_cast<double>(v - static_cast<float>(ri));

    const int ids[4] = {
        ri * stride + ci,
        ri * stride + ci + 1,
        (ri + 1) * stride + ci,
        (ri + 1) * stride + ci + 1,
    };
    const double ws[4] = {
        (1.0 - fu) * (1.0 - fv),
        fu * (1.0 - fv),
        (1.0 - fu) * fv,
        fu * fv,
    };

    const double dx = static_cast<double>(sampleDelta[i].X);
    const double dy = static_cast<double>(sampleDelta[i].Y);
    for (int a = 0; a < 4; ++a) {
      rhsX[static_cast<size_t>(ids[a])] += ws[a] * dx;
      rhsY[static_cast<size_t>(ids[a])] += ws[a] * dy;
      for (int b = 0; b < 4; ++b) {
        M[static_cast<size_t>(ids[a] * nCtrl + ids[b])] += ws[a] * ws[b];
      }
    }
  }

  // First-order Laplacian smoothness + tiny anchor to mean displacement (prevents border spikes)
  const double lambdaSmooth = 0.04 * std::max(1.0, static_cast<double>(sampleUv.size()) / static_cast<double>(nCtrl));
  const double lambdaPrior = 1e-4;
  auto addEdge = [&](int a, int b) {
    M[static_cast<size_t>(a * nCtrl + a)] += lambdaSmooth;
    M[static_cast<size_t>(b * nCtrl + b)] += lambdaSmooth;
    M[static_cast<size_t>(a * nCtrl + b)] -= lambdaSmooth;
    M[static_cast<size_t>(b * nCtrl + a)] -= lambdaSmooth;
  };
  for (int r = 0; r <= rows; ++r) {
    for (int c = 0; c <= cols; ++c) {
      const int idx = r * stride + c;
      if (c < cols) addEdge(idx, idx + 1);
      if (r < rows) addEdge(idx, idx + stride);
      M[static_cast<size_t>(idx * nCtrl + idx)] += lambdaPrior;
      rhsX[static_cast<size_t>(idx)] += lambdaPrior * meanDx;
      rhsY[static_cast<size_t>(idx)] += lambdaPrior * meanDy;
    }
  }

  std::vector<double> solX, solY;
  if (SolveLinearSystem(nCtrl, M, rhsX, solX) && SolveLinearSystem(nCtrl, M, rhsY, solY)) {
    for (int k = 0; k < nCtrl; ++k) {
      result[static_cast<size_t>(k)] = {
          static_cast<float>(solX[static_cast<size_t>(k)]),
          static_cast<float>(solY[static_cast<size_t>(k)]),
      };
    }
  } else {
    for (int k = 0; k < nCtrl; ++k) {
      result[static_cast<size_t>(k)] = {static_cast<float>(meanDx), static_cast<float>(meanDy)};
    }
  }
  return result;
}

std::string SanitizeExportId(const std::string& raw, const std::string& fallback) {
  std::string out;
  for (unsigned char c : raw) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_') {
      out.push_back(static_cast<char>(c));
    } else if (c == '-' || c == ' ' || c == '.') {
      out.push_back('_');
    }
  }
  while (!out.empty() && out.front() == '_') out.erase(out.begin());
  while (!out.empty() && out.back() == '_') out.pop_back();
  return out.empty() ? fallback : out;
}

struct ExportParamSpec {
  std::string id;
  std::string nameEn;
  std::string nameZh;
  float minVal;
  float maxVal;
  float defaultVal;
};

const std::vector<ExportParamSpec>& GetCanonicalExportParams() {
  static const std::vector<ExportParamSpec> kParams = {
      {"ParamAngleX", "Angle X", "左右转头", -30.0f, 30.0f, 0.0f},
      {"ParamAngleY", "Angle Y", "上下抬头", -30.0f, 30.0f, 0.0f},
      {"ParamAngleZ", "Angle Z", "歪头倾斜", -30.0f, 30.0f, 0.0f},
      {"ParamEyeLOpen", "Left Eye Open", "左眼开合", 0.0f, 1.25f, 1.0f},
      {"ParamEyeROpen", "Right Eye Open", "右眼开合", 0.0f, 1.25f, 1.0f},
      {"ParamEyeLSmile", "Left Eye Smile", "左眼微笑", 0.0f, 1.0f, 0.0f},
      {"ParamEyeRSmile", "Right Eye Smile", "右眼微笑", 0.0f, 1.0f, 0.0f},
      {"ParamEyeBallX", "Gaze X", "视线左右", -1.0f, 1.0f, 0.0f},
      {"ParamEyeBallY", "Gaze Y", "视线上下", -1.0f, 1.0f, 0.0f},
      {"ParamEyeStarry", "Starry Eyes", "星星眼", 0.0f, 1.0f, 0.0f},
      {"ParamBrowLY", "Left Brow Y", "左眉上下", -1.0f, 1.0f, 0.0f},
      {"ParamBrowRY", "Right Brow Y", "右眉上下", -1.0f, 1.0f, 0.0f},
      {"ParamBrowLAngle", "Left Brow Angle", "左眉角度", -1.0f, 1.0f, 0.0f},
      {"ParamBrowRAngle", "Right Brow Angle", "右眉角度", -1.0f, 1.0f, 0.0f},
      {"ParamMouthOpenY", "Mouth Open", "张嘴", 0.0f, 1.0f, 0.0f},
      {"ParamMouthForm", "Mouth Form", "嘴型笑撇", -1.0f, 1.0f, 0.0f},
      {"ParamMouthTongueOut", "Tongue Out", "吐舌", 0.0f, 1.0f, 0.0f},
      {"ParamCheek", "Cheek Blush", "脸红", 0.0f, 1.0f, 0.0f},
      {"ParamBodyAngleX", "Body X", "身体左右", -10.0f, 10.0f, 0.0f},
      {"ParamBodyAngleY", "Body Y", "身体上下", -10.0f, 10.0f, 0.0f},
      {"ParamBodyAngleZ", "Body Z", "身体倾斜", -10.0f, 10.0f, 0.0f},
      {"ParamBreath", "Breath", "呼吸", 0.0f, 1.0f, 0.0f},
      {"ParamEarL", "Left Ear Droop", "左耳耷拉", -1.0f, 1.0f, 0.0f},
      {"ParamEarR", "Right Ear Droop", "右耳耷拉", -1.0f, 1.0f, 0.0f},
      {"ParamTailWag", "Tail Wag", "尾巴摇动", -1.0f, 1.0f, 0.0f},
      {"ParamHairFront", "Hair Front Physics", "前发物理", -1.0f, 1.0f, 0.0f},
      {"ParamHairSideL", "Hair Side L Physics", "左侧发物理", -1.0f, 1.0f, 0.0f},
      {"ParamHairSideR", "Hair Side R Physics", "右侧发物理", -1.0f, 1.0f, 0.0f},
      {"ParamHairBack", "Hair Back Physics", "后发物理", -1.0f, 1.0f, 0.0f},
      {"ParamAhoge", "Ahoge Physics", "呆毛物理", -1.0f, 1.0f, 0.0f},
      {"ParamCatEarBounce", "Ear Bounce Physics", "兽耳物理", -1.0f, 1.0f, 0.0f},
      {"ParamSkirtSway", "Skirt Physics", "裙摆物理", -1.0f, 1.0f, 0.0f},
      {"ParamRibbonSway", "Ribbon Physics", "丝带物理", -1.0f, 1.0f, 0.0f},
      {"ParamTailSway", "Tail Physics", "尾巴物理", -1.0f, 1.0f, 0.0f},
      {"ParamBustX", "Bust X Physics", "胸部物理X", -1.0f, 1.0f, 0.0f},
      {"ParamBustY", "Bust Y Physics", "胸部物理Y", -1.0f, 1.0f, 0.0f},
  };
  return kParams;
}

void ApplyVirtualExportParam(ParamValues& pv, const std::string& id, float val) {
  if (id == "ParamHairSideL") {
    pv[ParamId::ParamHairSideL1] = val;
    pv[ParamId::ParamHairSideL2] = val;
    pv[ParamId::ParamHairSide1] = val;
    pv[ParamId::ParamHairSide2] = val;
    return;
  }
  if (id == "ParamHairSideR") {
    pv[ParamId::ParamHairSideR1] = val;
    pv[ParamId::ParamHairSideR2] = val;
    pv[ParamId::ParamHairSide1] = val;
    pv[ParamId::ParamHairSide2] = val;
    return;
  }
  if (id == "ParamHairBack") {
    pv[ParamId::ParamHairBack1] = val;
    pv[ParamId::ParamHairBack2] = val;
    return;
  }
  if (auto pid = ParamIdFromName(id)) {
    pv[*pid] = val;
  }
}

nlohmann::json BuildPhysics3Json(const std::set<std::string>& usedPhysicsOutputs) {
  struct GroupTemplate {
    const char* id;
    const char* outParam;
    const char* inParam1;
    float inW1;
    const char* inType1;
    const char* inParam2;
    float inW2;
    const char* inType2;
    float delay;
    float mobility;
    float accel;
    float radius;
    float outScale;
  };
  static const GroupTemplate kGroups[] = {
      {"PhysicsSettingHairFront", "ParamHairFront", "ParamAngleX", 60.0f, "X", "ParamAngleZ", 60.0f, "Angle", 0.85f, 0.90f, 1.25f, 6.0f, 12.0f},
      {"PhysicsSettingHairSideL", "ParamHairSideL", "ParamAngleX", 55.0f, "X", "ParamAngleZ", 75.0f, "Angle", 0.90f, 0.92f, 1.15f, 8.0f, 11.0f},
      {"PhysicsSettingHairSideR", "ParamHairSideR", "ParamAngleX", 55.0f, "X", "ParamAngleZ", 75.0f, "Angle", 0.90f, 0.92f, 1.15f, 8.0f, 11.0f},
      {"PhysicsSettingHairBack", "ParamHairBack", "ParamAngleX", 45.0f, "X", "ParamAngleZ", 80.0f, "Angle", 0.95f, 0.94f, 1.05f, 10.0f, 10.0f},
      {"PhysicsSettingAhoge", "ParamAhoge", "ParamAngleX", 65.0f, "X", "ParamAngleZ", 70.0f, "Angle", 0.72f, 0.95f, 1.45f, 5.0f, 14.0f},
      {"PhysicsSettingCatEar", "ParamCatEarBounce", "ParamAngleY", 65.0f, "Y", "ParamAngleZ", 65.0f, "Angle", 0.65f, 0.88f, 1.55f, 4.5f, 13.0f},
      {"PhysicsSettingSkirt", "ParamSkirtSway", "ParamBodyAngleX", 70.0f, "X", "ParamBodyAngleZ", 70.0f, "Angle", 0.92f, 0.90f, 1.10f, 9.0f, 11.0f},
      {"PhysicsSettingRibbon", "ParamRibbonSway", "ParamBodyAngleX", 65.0f, "X", "ParamAngleZ", 50.0f, "Angle", 0.82f, 0.92f, 1.25f, 7.0f, 12.0f},
      {"PhysicsSettingTail", "ParamTailSway", "ParamBodyAngleX", 70.0f, "X", "ParamBodyAngleZ", 70.0f, "Angle", 0.98f, 0.94f, 1.00f, 11.0f, 10.0f},
      {"PhysicsSettingBustX", "ParamBustX", "ParamBodyAngleX", 65.0f, "X", "ParamAngleX", 35.0f, "X", 0.68f, 0.85f, 1.50f, 4.5f, 12.0f},
      {"PhysicsSettingBustY", "ParamBustY", "ParamBodyAngleY", 65.0f, "Y", "ParamBreath", 35.0f, "Y", 0.65f, 0.85f, 1.55f, 4.5f, 12.0f},
  };

  nlohmann::json settings = nlohmann::json::array();
  int totalInputs = 0;
  int totalOutputs = 0;
  int totalVerts = 0;
  for (const auto& g : kGroups) {
    if (!usedPhysicsOutputs.count(g.outParam)) continue;
    settings.push_back({
        {"Id", g.id},
        {"Input", {
            {{"Source", {{"Target", "Parameter"}, {"Id", g.inParam1}}}, {"Weight", g.inW1}, {"Type", g.inType1}, {"Reflect", false}},
            {{"Source", {{"Target", "Parameter"}, {"Id", g.inParam2}}}, {"Weight", g.inW2}, {"Type", g.inType2}, {"Reflect", false}},
        }},
        {"Output", {
            {{"Destination", {{"Target", "Parameter"}, {"Id", g.outParam}}}, {"VertexIndex", 1}, {"Scale", g.outScale}, {"Weight", 100.0f}, {"Type", "Angle"}, {"Reflect", false}},
        }},
        {"Vertices", {
            {{"Position", {{"X", 0.0f}, {"Y", 0.0f}}}, {"Mobility", 1.0f}, {"Delay", 1.0f}, {"Acceleration", 1.0f}, {"Radius", 0.0f}},
            {{"Position", {{"X", 0.0f}, {"Y", g.radius}}}, {"Mobility", g.mobility}, {"Delay", g.delay}, {"Acceleration", g.accel}, {"Radius", g.radius}},
        }},
        {"Normalization", {
            {"Position", {{"Minimum", -10.0f}, {"Default", 0.0f}, {"Maximum", 10.0f}}},
            {"Angle", {{"Minimum", -10.0f}, {"Default", 0.0f}, {"Maximum", 10.0f}}},
        }},
    });
    totalInputs += 2;
    totalOutputs += 1;
    totalVerts += 2;
  }

  return {
      {"Version", 3},
      {"Meta", {
          {"PhysicsSettingCount", static_cast<int>(settings.size())},
          {"TotalInputCount", totalInputs},
          {"TotalOutputCount", totalOutputs},
          {"VertexCount", totalVerts},
          {"Fps", 60},
          {"EffectiveForces", {
              {"Gravity", {{"X", 0.0f}, {"Y", -1.0f}}},
              {"Wind", {{"X", 0.0f}, {"Y", 0.0f}}},
          }},
          {"PhysicsDictionary", nlohmann::json::array()},
      }},
      {"PhysicsSettings", settings},
  };
}

}  // namespace

bool LangRigEngine::ExportToMoc3(
    const std::filesystem::path& outDir,
    const Moc3ExportOptions& options,
    nlohmann::json* outReport,
    std::string* outError) {
  if (!modelLoaded_ || parts_.empty()) {
    if (outError) *outError = "NO_MODEL_LOADED";
    return false;
  }

  std::error_code ec;
  fs::create_directories(outDir, ec);
  if (ec) {
    if (outError) *outError = "CREATE_OUT_DIR_FAILED: " + ec.message();
    return false;
  }

  const std::string modelId = SanitizeExportId(
      !options.modelId.empty() ? options.modelId : manifest_.id, "langrig_model");
  const std::string modelName = !options.modelName.empty() ? options.modelName : manifest_.modelName;

  const fs::path texDir = outDir / "textures";
  const fs::path exprDir = outDir / "expressions";
  fs::create_directories(texDir, ec);
  if (options.includeExpressions) fs::create_directories(exprDir, ec);

  const fs::path mocPath = outDir / (modelId + ".moc3");
  const fs::path model3Path = outDir / (modelId + ".model3.json");
  const fs::path physics3Path = outDir / (modelId + ".physics3.json");
  const fs::path cdi3Path = outDir / (modelId + ".cdi3.json");

  // -------------------------------------------------------------------------
  // Fast path: already native .moc3-backed model -> package cleanly with updated expressions
  // -------------------------------------------------------------------------
  if (moc3Active_ && moc3Model_ && fs::is_regular_file(currentMoc3Path_, ec)) {
    fs::copy_file(currentMoc3Path_, mocPath, fs::copy_options::overwrite_existing, ec);
    if (ec) {
      if (outError) *outError = "COPY_MOC3_FAILED: " + ec.message();
      return false;
    }
    std::vector<std::string> relTextures;
    for (size_t i = 0; i < currentMoc3TexturePaths_.size(); ++i) {
      char fname[64];
      std::snprintf(fname, sizeof(fname), "texture_%02zu.png", i);
      fs::copy_file(currentMoc3TexturePaths_[i], texDir / fname, fs::copy_options::overwrite_existing, ec);
      relTextures.push_back(std::string("textures/") + fname);
    }
    bool hasPhys = false;
    if (options.includePhysics && !currentMoc3PhysicsPath_.empty() && fs::is_regular_file(currentMoc3PhysicsPath_, ec)) {
      fs::copy_file(currentMoc3PhysicsPath_, physics3Path, fs::copy_options::overwrite_existing, ec);
      hasPhys = !ec;
    }

    nlohmann::json expList = nlohmann::json::array();
    if (options.includeExpressions) {
      for (const auto& ep : manifest_.expressions) {
        if (ep.id == "default" || ep.rawParams.empty()) continue;
        nlohmann::json paramsArr = nlohmann::json::array();
        for (const auto& [k, op] : ep.rawParams) {
          const char* bStr = op.blend == ExpressionBlendMode::Add
                                 ? "Add"
                                 : (op.blend == ExpressionBlendMode::Multiply ? "Multiply" : "Overwrite");
          paramsArr.push_back({{"Id", k}, {"Value", op.value}, {"Blend", bStr}});
        }
        const std::string expFile = SanitizeExportId(ep.id, "expr") + ".exp3.json";
        nlohmann::json expDoc = {{"Type", "Live2D Expression"}, {"Parameters", paramsArr}};
        std::ofstream efs(exprDir / expFile, std::ios::binary | std::ios::trunc);
        efs << expDoc.dump(2) << "\n";
        expList.push_back({{"Name", ep.name}, {"File", "expressions/" + expFile}});
      }
    }

    nlohmann::json fileRefs = {
        {"Moc", modelId + ".moc3"},
        {"Textures", relTextures},
    };
    if (hasPhys) fileRefs["Physics"] = modelId + ".physics3.json";
    if (!expList.empty()) fileRefs["Expressions"] = expList;

    nlohmann::json m3 = {
        {"Version", 3},
        {"FileReferences", fileRefs},
        {"Groups", {
            {{"Target", "Parameter"}, {"Name", "EyeBlink"},
             {"Ids", manifest_.moc3Runtime.eyeBlinkParams.empty()
                         ? std::vector<std::string>{"ParamEyeLOpen", "ParamEyeROpen"}
                         : manifest_.moc3Runtime.eyeBlinkParams}},
            {{"Target", "Parameter"}, {"Name", "LipSync"},
             {"Ids", manifest_.moc3Runtime.lipSyncParams.empty()
                         ? std::vector<std::string>{"ParamMouthOpenY"}
                         : manifest_.moc3Runtime.lipSyncParams}},
        }},
    };
    std::ofstream m3fs(model3Path, std::ios::binary | std::ios::trunc);
    m3fs << m3.dump(2) << "\n";

    if (outReport) {
      *outReport = {
          {"ok", true},
          {"mode", "moc3-passthrough"},
          {"modelId", modelId},
          {"modelName", modelName},
          {"moc3Path", mocPath.string()},
          {"model3Path", model3Path.string()},
          {"textureCount", static_cast<int>(relTextures.size())},
          {"artMeshCount", moc3Model_->GetDrawableCount()},
          {"parameterCount", moc3Model_->GetParameterCount()},
          {"expressionsExported", static_cast<int>(expList.size())},
          {"hasPhysics3", hasPhys},
      };
    }
    return true;
  }

  // -------------------------------------------------------------------------
  // Full Native LangRig v1 -> Live2D .moc3 (v3) Synthesis Pipeline
  // -------------------------------------------------------------------------
  ComPtr<IWICImagingFactory> wicFactory;
  if (FAILED(CoCreateInstance(
          CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wicFactory))) ||
      !wicFactory) {
    if (outError) *outError = "WIC_FACTORY_INIT_FAILED";
    return false;
  }

  // 1. Collect exportable parts and decode lossless straight RGBA textures
  struct ExportPart {
    size_t engineIdx = 0;
    StraightRgbaImage img;
    PackedAtlasRect atlasRect;
    std::vector<moc3_native::Vec2> restWorldPos;
    std::vector<moc3_native::Vec2> uvsTopDown;
    std::vector<uint16_t> indices;
    float restOpacity = 1.0f;
    float restDrawOrder = 500.0f;
    int exportedMeshIdx = -1;
  };

  std::vector<ExportPart> eParts;
  std::unordered_map<size_t, size_t> engineIdxToExportIdx;
  const uint32_t atlasSize = std::clamp<uint32_t>(options.atlasSize, 512u, 4096u);
  const uint32_t pad = std::clamp<uint32_t>(options.atlasPadding, 2u, 16u);
  const uint32_t maxPartEdge = atlasSize - pad * 2;

  for (size_t i = 0; i < parts_.size(); ++i) {
    const auto& lp = parts_[i];
    if (lp.vertCount < 3 || lp.indexCount < 3 || lp.texPath.empty()) continue;
    StraightRgbaImage img;
    if (!DecodeStraightRgbaWic(wicFactory.Get(), lp.texPath, img)) continue;
    if (img.width > maxPartEdge || img.height > maxPartEdge) {
      const float sc = std::min(
          static_cast<float>(maxPartEdge) / static_cast<float>(img.width),
          static_cast<float>(maxPartEdge) / static_cast<float>(img.height));
      img = DownscaleStraightRgba(
          img,
          std::max(1u, static_cast<uint32_t>(std::lround(img.width * sc))),
          std::max(1u, static_cast<uint32_t>(std::lround(img.height * sc))));
    }
    ExportPart ep;
    ep.engineIdx = i;
    ep.img = std::move(img);
    engineIdxToExportIdx[i] = eParts.size();
    eParts.push_back(std::move(ep));
  }
  if (eParts.empty()) {
    if (outError) *outError = "NO_EXPORTABLE_PARTS";
    return false;
  }

  // 2. Shelf-pack all part sprites into 2048/4096 PNG atlases (tallest first)
  std::vector<size_t> packOrder(eParts.size());
  std::iota(packOrder.begin(), packOrder.end(), 0);
  std::stable_sort(packOrder.begin(), packOrder.end(), [&](size_t a, size_t b) {
    return eParts[a].img.height > eParts[b].img.height;
  });

  std::vector<AtlasPage> pages;
  auto addPage = [&]() -> AtlasPage& {
    AtlasPage p;
    p.size = atlasSize;
    p.curX = pad;
    p.curY = pad;
    p.rowH = 0;
    p.rgba.assign(static_cast<size_t>(atlasSize) * atlasSize * 4, 0);
    pages.push_back(std::move(p));
    return pages.back();
  };
  addPage();

  for (size_t idx : packOrder) {
    auto& ep = eParts[idx];
    const uint32_t w = ep.img.width;
    const uint32_t h = ep.img.height;
    int chosenPage = -1;
    uint32_t px = 0, py = 0;

    for (size_t pi = 0; pi < pages.size(); ++pi) {
      auto& pg = pages[pi];
      if (pg.curX + w + pad <= pg.size && pg.curY + h + pad <= pg.size) {
        chosenPage = static_cast<int>(pi);
        px = pg.curX;
        py = pg.curY;
        pg.curX += w + pad;
        pg.rowH = std::max(pg.rowH, h);
        break;
      }
      if (pad + w + pad <= pg.size && pg.curY + pg.rowH + pad + h + pad <= pg.size) {
        pg.curY += pg.rowH + pad;
        pg.curX = pad;
        pg.rowH = h;
        chosenPage = static_cast<int>(pi);
        px = pg.curX;
        py = pg.curY;
        pg.curX += w + pad;
        break;
      }
    }
    if (chosenPage < 0) {
      auto& pg = addPage();
      chosenPage = static_cast<int>(pages.size()) - 1;
      px = pg.curX;
      py = pg.curY;
      pg.curX += w + pad;
      pg.rowH = h;
    }

    BlitWithExtrusion(pages[static_cast<size_t>(chosenPage)], ep.img, px, py);
    ep.atlasRect = {chosenPage, px, py, w, h};
    ep.img.rgba.clear();
    ep.img.rgba.shrink_to_fit();
  }

  std::vector<std::string> relTextures;
  for (size_t pi = 0; pi < pages.size(); ++pi) {
    char fname[64];
    std::snprintf(fname, sizeof(fname), "texture_%02zu.png", pi);
    const fs::path texOut = texDir / fname;
    if (!qitide::SavePixelBufferToPngWicWithFactory(
            wicFactory.Get(), pages[pi].rgba.data(), atlasSize, atlasSize,
            atlasSize * 4, /*isBgra=*/false, /*unpremultiply=*/false, texOut)) {
      if (outError) *outError = "ATLAS_PNG_WRITE_FAILED";
      return false;
    }
    relTextures.push_back(std::string("textures/") + fname);
  }
  pages.clear();

  // 3. Coordinate conversion & rest pose sampling using exact LangRig C++20 CPU deformation!
  const float canvasW = std::max(1.0f, manifest_.canvasWidth);
  const float canvasH = std::max(1.0f, manifest_.canvasHeight);
  const float originX = canvasW * 0.5f;
  const float originY = canvasH * 0.5f;
  const float ppu = canvasH;
  auto toWorld = [&](float px, float py) -> moc3_native::Vec2 {
    // .moc3 with canvasFlag=0 stores Y-down coordinates; Cubism Core & NativeMoc3Model flip Y on output
    return {(px - originX) / ppu, (py - originY) / ppu};
  };

  // Preserve live engine state across export sampling
  const ParamValues savedUiParams = uiParams_;
  const ParamValues savedLastDeformed = lastDeformedParams_;
  const bool savedHasDeformed = hasDeformedFrame_;
  const bool savedForceFull = forceFullDeform_;
  const bool active9Axis = viewCfg_.head9AxisEnabled && manifest_.head9Axis.present;

  struct SampledPose {
    std::vector<std::vector<moc3_native::Vec2>> worldPos;
    std::vector<float> opacity;
    std::vector<float> drawOrder;
  };

  // Precompute min/max zIndex across parts so Cubism drawOrder maps cleanly onto [100..900]
  float zMin = 1e9f, zMax = -1e9f;
  for (const auto& ep : eParts) {
    const float z = parts_[ep.engineIdx].meta.zIndex;
    if (z < zMin) zMin = z;
    if (z > zMax) zMax = z;
  }
  const float zSpan = std::max(1.0f, zMax - zMin);

  auto evalPose = [&](const ParamValues& pv) -> SampledPose {
    ParamValues evalP = pv;
    if (skeleton_.HasSkeleton()) {
      skeleton_.Solve(0.0f, evalP, true);
    }
    UpdateFrameDeformation(evalP, 0.0f, active9Axis, /*forceExact=*/true);

    SampledPose sp;
    sp.worldPos.resize(eParts.size());
    sp.opacity.resize(eParts.size(), 1.0f);
    sp.drawOrder.resize(eParts.size(), 500.0f);

    // Compute live z-rank from drawOrder_ (captures dynamic zShiftByAngleX!)
    std::unordered_map<size_t, float> liveRank;
    for (size_t r = 0; r < drawOrder_.size(); ++r) {
      liveRank[drawOrder_[r]] = 100.0f + 800.0f * (static_cast<float>(r) / std::max<size_t>(1, drawOrder_.size() - 1));
    }

    for (size_t ei = 0; ei < eParts.size(); ++ei) {
      const auto& lp = parts_[eParts[ei].engineIdx];
      sp.worldPos[ei].resize(lp.vertCount);
      for (size_t v = 0; v < lp.vertCount; ++v) {
        sp.worldPos[ei][v] = toWorld(lp.deformedPositions[v * 2], lp.deformedPositions[v * 2 + 1]);
      }
      sp.opacity[ei] = lp.meta.visible ? std::clamp(lp.liveOpacity, 0.0f, 1.0f) : 0.0f;
      auto rit = liveRank.find(eParts[ei].engineIdx);
      sp.drawOrder[ei] = (rit != liveRank.end())
                             ? rit->second
                             : (100.0f + 800.0f * ((lp.meta.zIndex - zMin) / zSpan));
    }
    return sp;
  };

  ParamValues restParams;
  restParams[ParamId::ParamMouthForm] = 0.0f;
  restParams[ParamId::ParamCheek] = 0.0f;
  restParams[ParamId::ParamBreath] = 0.0f;
  const SampledPose restPose = evalPose(restParams);

  // Build static UVs & triangle indices for every ExportPart
  const float invAtlas = 1.0f / static_cast<float>(atlasSize);
  for (size_t ei = 0; ei < eParts.size(); ++ei) {
    auto& ep = eParts[ei];
    const auto& lp = parts_[ep.engineIdx];
    ep.restWorldPos = restPose.worldPos[ei];
    ep.restOpacity = restPose.opacity[ei];
    ep.restDrawOrder = restPose.drawOrder[ei];

    ep.uvsTopDown.resize(lp.vertCount);
    for (size_t v = 0; v < lp.vertCount; ++v) {
      const float tu = lp.texUvs[v * 2];
      const float tv = lp.texUvs[v * 2 + 1];
      ep.uvsTopDown[v] = {
          (static_cast<float>(ep.atlasRect.x) + tu * static_cast<float>(ep.atlasRect.w)) * invAtlas,
          (static_cast<float>(ep.atlasRect.y) + tv * static_cast<float>(ep.atlasRect.h)) * invAtlas,
      };
    }

    if (lp.isCustomMesh && lp.meta.customMesh.has_value()) {
      const auto& cm = *lp.meta.customMesh;
      ep.indices.reserve((cm.indices.size() / 3u) * 3u);
      for (size_t t = 0; t + 2 < cm.indices.size(); t += 3) {
        ep.indices.push_back(static_cast<uint16_t>(std::min<uint32_t>(cm.indices[t], static_cast<uint32_t>(lp.vertCount - 1))));
        ep.indices.push_back(static_cast<uint16_t>(std::min<uint32_t>(cm.indices[t + 1], static_cast<uint32_t>(lp.vertCount - 1))));
        ep.indices.push_back(static_cast<uint16_t>(std::min<uint32_t>(cm.indices[t + 2], static_cast<uint32_t>(lp.vertCount - 1))));
      }
    } else {
      ep.indices.reserve(static_cast<size_t>(lp.rows * lp.cols * 6));
      for (int r = 0; r < lp.rows; ++r) {
        for (int c = 0; c < lp.cols; ++c) {
          const uint16_t tl = static_cast<uint16_t>(r * (lp.cols + 1) + c);
          const uint16_t tr = static_cast<uint16_t>(tl + 1);
          const uint16_t bl = static_cast<uint16_t>(tl + lp.cols + 1);
          const uint16_t br = static_cast<uint16_t>(bl + 1);
          ep.indices.push_back(tl); ep.indices.push_back(bl); ep.indices.push_back(tr);
          ep.indices.push_back(tr); ep.indices.push_back(bl); ep.indices.push_back(br);
        }
      }
    }
  }

  // 4. Sample canonical Head/Body deformer grid poses once across ALL parts (super fast: ~25 evalPose calls!)
  const std::vector<float> kAngleXY = {-30.0f, 0.0f, 30.0f};
  const std::vector<float> kAngleZ = {-30.0f, 0.0f, 30.0f};
  const std::vector<float> kBodyXY = {-10.0f, 0.0f, 10.0f};
  const std::vector<float> kBodyZ = {-10.0f, 0.0f, 10.0f};

  std::vector<SampledPose> headXYPoses;  // 9 poses: iy*3 + ix (Cubism binding order: param0 fastest!)
  headXYPoses.reserve(9);
  for (float ay : kAngleXY) {
    for (float ax : kAngleXY) {
      if (ax == 0.0f && ay == 0.0f) {
        headXYPoses.push_back(restPose);
      } else {
        ParamValues pv = restParams;
        pv[ParamId::ParamAngleX] = ax;
        pv[ParamId::ParamAngleY] = ay;
        headXYPoses.push_back(evalPose(pv));
      }
    }
  }

  std::vector<SampledPose> headZPoses;
  for (float az : kAngleZ) {
    if (az == 0.0f) headZPoses.push_back(restPose);
    else {
      ParamValues pv = restParams;
      pv[ParamId::ParamAngleZ] = az;
      headZPoses.push_back(evalPose(pv));
    }
  }

  std::vector<SampledPose> bodyXYPoses;
  bodyXYPoses.reserve(9);
  for (float by : kBodyXY) {
    for (float bx : kBodyXY) {
      if (bx == 0.0f && by == 0.0f) bodyXYPoses.push_back(restPose);
      else {
        ParamValues pv = restParams;
        pv[ParamId::ParamBodyAngleX] = bx;
        pv[ParamId::ParamBodyAngleY] = by;
        bodyXYPoses.push_back(evalPose(pv));
      }
    }
  }

  std::vector<SampledPose> bodyZPoses;
  for (float bz : kBodyZ) {
    if (bz == 0.0f) bodyZPoses.push_back(restPose);
    else {
      ParamValues pv = restParams;
      pv[ParamId::ParamBodyAngleZ] = bz;
      bodyZPoses.push_back(evalPose(pv));
    }
  }

  // Helper: compute max world displacement (in pixels) of part ei across a list of poses vs restPose
  auto maxPartMotionPx = [&](size_t ei, const std::vector<SampledPose>& poses, bool& outOpacityChanged) -> float {
    float maxPx = 0.0f;
    outOpacityChanged = false;
    const auto& rPos = restPose.worldPos[ei];
    const float rOp = restPose.opacity[ei];
    for (const auto& sp : poses) {
      if (std::fabs(sp.opacity[ei] - rOp) > 0.01f) outOpacityChanged = true;
      for (size_t v = 0; v < rPos.size(); ++v) {
        const float dx = (sp.worldPos[ei][v].X - rPos[v].X) * ppu;
        const float dy = (sp.worldPos[ei][v].Y - rPos[v].Y) * ppu;
        const float d = std::hypot(dx, dy);
        if (d > maxPx) maxPx = d;
      }
    }
    return maxPx;
  };

  // 5. Build Moc3Builder with Parts, Parameters, KeyTables, Hierarchical WarpDeformers & ArtMeshes
  moc3_native::Moc3Builder builder;
  builder.SetCanvas(canvasW, canvasH, originX, originY, ppu);

  const int rootPartIdx = builder.AddPart("PartRoot", -1, true);
  const std::unordered_map<std::string, int> groupPartIdx = {
      {"body", builder.AddPart("PartBody", rootPartIdx, true)},
      {"head", builder.AddPart("PartHead", rootPartIdx, true)},
      {"face", builder.AddPart("PartFace", rootPartIdx, true)},
      {"hair", builder.AddPart("PartHair", rootPartIdx, true)},
      {"accessory", builder.AddPart("PartAccessory", rootPartIdx, true)},
  };

  std::unordered_map<std::string, int> paramIdxById;
  for (const auto& ps : GetCanonicalExportParams()) {
    paramIdxById[ps.id] = builder.AddParameter(ps.id, ps.minVal, ps.maxVal, ps.defaultVal, false);
  }

  const int ktAx = builder.AddKeyTable(paramIdxById["ParamAngleX"], kAngleXY);
  const int ktAy = builder.AddKeyTable(paramIdxById["ParamAngleY"], kAngleXY);
  const int ktAz = builder.AddKeyTable(paramIdxById["ParamAngleZ"], kAngleZ);
  const int ktBx = builder.AddKeyTable(paramIdxById["ParamBodyAngleX"], kBodyXY);
  const int ktBy = builder.AddKeyTable(paramIdxById["ParamBodyAngleY"], kBodyXY);
  const int ktBz = builder.AddKeyTable(paramIdxById["ParamBodyAngleZ"], kBodyZ);

  const int bindHeadXY = builder.AddBinding({ktAx, ktAy});
  const int bindHeadZ = builder.AddBinding({ktAz});
  const int bindBodyXY = builder.AddBinding({ktBx, ktBy});
  const int bindBodyZ = builder.AddBinding({ktBz});

  // Cache local pose evaluations by key string so 83 parts share sampled poses in milliseconds!
  std::unordered_map<std::string, SampledPose> localPoseCache;
  auto getLocalPose = [&](const std::vector<std::pair<std::string, float>>& kv) -> const SampledPose& {
    std::string key;
    for (const auto& [k, v] : kv) {
      char buf[64];
      std::snprintf(buf, sizeof(buf), "%s=%.3f;", k.c_str(), v);
      key += buf;
    }
    auto it = localPoseCache.find(key);
    if (it != localPoseCache.end()) return it->second;
    ParamValues pv = restParams;
    for (const auto& [k, v] : kv) ApplyVirtualExportParam(pv, k, v);
    auto [ins, ok] = localPoseCache.emplace(std::move(key), evalPose(pv));
    return ins->second;
  };

  // Determine local ArtMesh parameter axes for each part based on its LangRig PartRole
  struct LocalAxis {
    std::string paramId;
    std::vector<float> keys;
  };
  auto pickLocalAxes = [&](const LoadedPart& lp) -> std::vector<LocalAxis> {
    const bool isLeft = lp.sideSign >= 0.0f;
    switch (lp.role) {
      case PartRole::EYE_SCLERA:
      case PartRole::EYE_LASHES_UPPER:
      case PartRole::EYE_LASHES_LOWER:
      case PartRole::EYE_CREASE:
      case PartRole::EYE_CLOSED:
      case PartRole::EYE_GENERIC:
        return {
            {isLeft ? "ParamEyeLOpen" : "ParamEyeROpen", {0.0f, 0.45f, 1.0f, 1.25f}},
            {isLeft ? "ParamEyeLSmile" : "ParamEyeRSmile", {0.0f, 1.0f}},
        };
      case PartRole::EYE_IRIS:
      case PartRole::EYE_PUPIL:
      case PartRole::EYE_HIGHLIGHT_MAIN:
      case PartRole::EYE_HIGHLIGHT_SUB:
        return {
            {"ParamEyeBallX", {-1.0f, 0.0f, 1.0f}},
            {"ParamEyeBallY", {-1.0f, 0.0f, 1.0f}},
        };
      case PartRole::EYE_STARRY:
        return {
            {"ParamEyeStarry", {0.0f, 1.0f}},
            {"ParamEyeBallX", {-1.0f, 0.0f, 1.0f}},
        };
      case PartRole::BROW:
        return {
            {isLeft ? "ParamBrowLY" : "ParamBrowRY", {-1.0f, 0.0f, 1.0f}},
            {isLeft ? "ParamBrowLAngle" : "ParamBrowRAngle", {-1.0f, 0.0f, 1.0f}},
        };
      case PartRole::MOUTH_CLOSED:
      case PartRole::MOUTH_POUT:
      case PartRole::MOUTH_CAVITY:
      case PartRole::MOUTH_TEETH:
      case PartRole::MOUTH_GENERIC:
        return {
            {"ParamMouthOpenY", {0.0f, 0.35f, 0.75f, 1.0f}},
            {"ParamMouthForm", {-1.0f, 0.0f, 1.0f}},
        };
      case PartRole::MOUTH_TONGUE:
      case PartRole::MOUTH_TONGUE_OUT:
        return {
            {"ParamMouthOpenY", {0.0f, 0.4f, 1.0f}},
            {"ParamMouthTongueOut", {0.0f, 1.0f}},
        };
      case PartRole::BLUSH:
        return {{"ParamCheek", {0.0f, 1.0f}}};
      case PartRole::HAIR_BANGS:
        return {{"ParamHairFront", {-1.0f, 0.0f, 1.0f}}};
      case PartRole::HAIR_SIDE:
      case PartRole::TWINTAIL:
        return {{isLeft ? "ParamHairSideL" : "ParamHairSideR", {-1.0f, 0.0f, 1.0f}}};
      case PartRole::BACK_HAIR_WARP:
      case PartRole::HAIR_BACK_STRAND:
        return {{"ParamHairBack", {-1.0f, 0.0f, 1.0f}}};
      case PartRole::AHOGE:
        return {{"ParamAhoge", {-1.0f, 0.0f, 1.0f}}};
      case PartRole::CAT_EAR:
      case PartRole::HEAD_FIN:
        return {
            {"ParamCatEarBounce", {-1.0f, 0.0f, 1.0f}},
            {isLeft ? "ParamEarL" : "ParamEarR", {-1.0f, 0.0f, 1.0f}},
        };
      case PartRole::SKIRT_PLEATED:
      case PartRole::CLOTH_SWAY:
        return {{"ParamSkirtSway", {-1.0f, 0.0f, 1.0f}}};
      case PartRole::RIBBON:
      case PartRole::WAIST_RIBBON:
      case PartRole::BUTTERFLY:
        return {{"ParamRibbonSway", {-1.0f, 0.0f, 1.0f}}};
      case PartRole::TAIL:
        return {
            {"ParamTailSway", {-1.0f, 0.0f, 1.0f}},
            {"ParamTailWag", {-1.0f, 0.0f, 1.0f}},
        };
      case PartRole::JACKET_TORSO:
      case PartRole::STRAP:
      case PartRole::CHEST_ACCESSORY:
        if (lp.bustMode != BustMode::NONE) {
          return {
              {"ParamBustX", {-1.0f, 0.0f, 1.0f}},
              {"ParamBustY", {-1.0f, 0.0f, 1.0f}},
              {"ParamBreath", {0.0f, 1.0f}},
          };
        }
        return {{"ParamBreath", {0.0f, 1.0f}}};
      default:
        return {{"ParamBreath", {0.0f, 1.0f}}};
    }
  };

  std::set<std::string> usedPhysicsOutputs;
  int warpCount = 0;

  // Build hierarchical WarpDeformers + ArtMesh for every exported part
  for (size_t ei = 0; ei < eParts.size(); ++ei) {
    auto& ep = eParts[ei];
    const auto& lp = parts_[ep.engineIdx];
    const auto git = groupPartIdx.find(lp.meta.group);
    const int partIdx = (git != groupPartIdx.end()) ? git->second : rootPartIdx;

    // World rest bounding box of this part (with generous margin so local motions remain inside [0..1]^2)
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
    for (const auto& p : ep.restWorldPos) {
      if (p.X < minX) minX = p.X;
      if (p.X > maxX) maxX = p.X;
      if (p.Y < minY) minY = p.Y;
      if (p.Y > maxY) maxY = p.Y;
    }
    const float rawW = std::max(0.01f, maxX - minX);
    const float rawH = std::max(0.01f, maxY - minY);
    const float padX = std::max(0.03f, rawW * 0.25f);
    const float padY = std::max(0.03f, rawH * 0.25f);
    const float boxX0 = minX - padX;
    const float boxY0 = minY - padY;
    const float boxW = rawW + padX * 2.0f;
    const float boxH = rawH + padY * 2.0f;

    // Precompute rest normalized (u,v) of each vertex inside [boxX0..boxX0+boxW] x [boxY0..boxY0+boxH]
    std::vector<moc3_native::Vec2> restLocalUv(ep.restWorldPos.size());
    for (size_t v = 0; v < ep.restWorldPos.size(); ++v) {
      restLocalUv[v] = {
          (ep.restWorldPos[v].X - boxX0) / boxW,
          (ep.restWorldPos[v].Y - boxY0) / boxH,
      };
    }

    int parentDef = -1;
    // Helper to append a chained WarpDeformer wrapping the exact same world box [boxX0..boxX0+boxW] x [boxY0..boxY0+boxH]
    auto appendWarpLevel = [&](const std::string& suffix,
                               int bindingIdx,
                               int rows,
                               int cols,
                               const std::vector<SampledPose>& poses,
                               bool includeOpacityRatio) {
      const int stride = cols + 1;
      const int nCtrl = (rows + 1) * stride;
      std::vector<moc3_native::Moc3WarpKeyformSpec> kfs;
      kfs.reserve(poses.size());

      std::vector<moc3_native::Vec2> deltas(ep.restWorldPos.size());
      for (const auto& sp : poses) {
        for (size_t v = 0; v < ep.restWorldPos.size(); ++v) {
          deltas[v] = {
              sp.worldPos[ei][v].X - ep.restWorldPos[v].X,
              sp.worldPos[ei][v].Y - ep.restWorldPos[v].Y,
          };
        }
        const auto ctrlDeltaWorld = FitWarpDisplacements(rows, cols, restLocalUv, deltas);

        moc3_native::Moc3WarpKeyformSpec wk;
        if (includeOpacityRatio && ep.restOpacity > 0.01f) {
          wk.opacity = std::clamp(sp.opacity[ei] / ep.restOpacity, 0.0f, 1.0f);
        } else {
          wk.opacity = 1.0f;
        }
        wk.points.resize(static_cast<size_t>(nCtrl));
        for (int r = 0; r <= rows; ++r) {
          const float vFrac = static_cast<float>(r) / static_cast<float>(rows);
          for (int c = 0; c <= cols; ++c) {
            const float uFrac = static_cast<float>(c) / static_cast<float>(cols);
            const int k = r * stride + c;
            if (parentDef < 0) {
              // Root deformer: points are in World Space
              wk.points[static_cast<size_t>(k)] = {
                  boxX0 + uFrac * boxW + ctrlDeltaWorld[static_cast<size_t>(k)].X,
                  boxY0 + vFrac * boxH + ctrlDeltaWorld[static_cast<size_t>(k)].Y,
              };
            } else {
              // Child of a same-box parent WarpDeformer: points are in parent's [0..1]x[0..1] local space!
              wk.points[static_cast<size_t>(k)] = {
                  uFrac + ctrlDeltaWorld[static_cast<size_t>(k)].X / boxW,
                  vFrac + ctrlDeltaWorld[static_cast<size_t>(k)].Y / boxH,
              };
            }
          }
        }
        kfs.push_back(std::move(wk));
      }

      parentDef = builder.AddWarpDeformer(
          "D_" + lp.meta.id + "_" + suffix, partIdx, parentDef, bindingIdx, rows, cols, kfs, true);
      warpCount++;
    };

    bool opChg = false;
    if (maxPartMotionPx(ei, bodyXYPoses, opChg) > 0.25f) {
      appendWarpLevel("BodyXY", bindBodyXY, 2, 2, bodyXYPoses, false);
    }
    if (maxPartMotionPx(ei, bodyZPoses, opChg) > 0.25f) {
      appendWarpLevel("BodyZ", bindBodyZ, 2, 2, bodyZPoses, false);
    }
    if (maxPartMotionPx(ei, headZPoses, opChg) > 0.25f) {
      // 3x3 grid captures smooth non-rigid gravity relaxation on back/side hair!
      appendWarpLevel("HeadZ", bindHeadZ, 3, 3, headZPoses, false);
    }
    bool headOpChg = false;
    const float headXYDisp = maxPartMotionPx(ei, headXYPoses, headOpChg);
    if (headXYDisp > 0.25f || headOpChg) {
      // 3x3 (16-point) grid captures exact Head 9-Axis & Skull 3D parallax!
      appendWarpLevel("HeadXY", bindHeadXY, 3, 3, headXYPoses, headOpChg);
    }

    // Check which candidate local axes actually affect this part's vertices or opacity
    auto candAxes = pickLocalAxes(lp);
    std::vector<LocalAxis> activeAxes;
    for (const auto& ax : candAxes) {
      bool changed = false;
      for (float kv : ax.keys) {
        const auto& sp = getLocalPose({{ax.paramId, kv}});
        if (std::fabs(sp.opacity[ei] - ep.restOpacity) > 0.01f) {
          changed = true;
          break;
        }
        for (size_t v = 0; v < ep.restWorldPos.size(); ++v) {
          const float dx = (sp.worldPos[ei][v].X - ep.restWorldPos[v].X) * ppu;
          const float dy = (sp.worldPos[ei][v].Y - ep.restWorldPos[v].Y) * ppu;
          if (std::hypot(dx, dy) > 0.20f) {
            changed = true;
            break;
          }
        }
        if (changed) break;
      }
      if (changed) {
        activeAxes.push_back(ax);
        if (ax.paramId.find("Hair") != std::string::npos ||
            ax.paramId == "ParamAhoge" || ax.paramId == "ParamCatEarBounce" ||
            ax.paramId == "ParamSkirtSway" || ax.paramId == "ParamRibbonSway" ||
            ax.paramId == "ParamTailSway" || ax.paramId == "ParamBustX" || ax.paramId == "ParamBustY") {
          usedPhysicsOutputs.insert(ax.paramId);
        }
      }
    }

    // If part has dynamic zShiftByAngleX and room for another axis, bind ParamAngleX for drawOrder swapping
    const bool wantsDynamicDrawOrder =
        lp.meta.zShiftByAngleX.has_value() && activeAxes.size() < 2;
    if (wantsDynamicDrawOrder) {
      activeAxes.push_back({"ParamAngleX", kAngleXY});
    }

    // Build ArtMesh binding & sample Cartesian grid of activeAxes (axis 0 varies fastest per Cubism spec!)
    std::vector<int> meshKtIds;
    size_t totalCombos = 1;
    for (const auto& ax : activeAxes) {
      meshKtIds.push_back(builder.AddKeyTable(paramIdxById[ax.paramId], ax.keys));
      totalCombos *= ax.keys.size();
    }
    const int meshBinding = builder.AddBinding(meshKtIds);

    std::vector<moc3_native::Moc3ArtMeshKeyformSpec> meshKfs;
    meshKfs.reserve(totalCombos);

    for (size_t combo = 0; combo < totalCombos; ++combo) {
      size_t rem = combo;
      std::vector<std::pair<std::string, float>> kvLocal;
      float axOverride = 0.0f;
      bool hasAxDrawOrder = false;
      for (const auto& ax : activeAxes) {
        const size_t kIdx = rem % ax.keys.size();
        rem /= ax.keys.size();
        if (wantsDynamicDrawOrder && ax.paramId == "ParamAngleX") {
          axOverride = ax.keys[kIdx];
          hasAxDrawOrder = true;
        } else {
          kvLocal.emplace_back(ax.paramId, ax.keys[kIdx]);
        }
      }

      const SampledPose& sp = kvLocal.empty() ? restPose : getLocalPose(kvLocal);
      moc3_native::Moc3ArtMeshKeyformSpec mk;
      mk.opacity = sp.opacity[ei];
      mk.drawOrder = sp.drawOrder[ei];
      if (hasAxDrawOrder) {
        const int hIdx = (axOverride < -1.0f) ? 3 : (axOverride > 1.0f ? 5 : 4);  // row ay=0 -> indices 3,4,5
        mk.drawOrder = headXYPoses[static_cast<size_t>(hIdx)].drawOrder[ei];
      }

      mk.positions.resize(ep.restWorldPos.size());
      for (size_t v = 0; v < ep.restWorldPos.size(); ++v) {
        const auto& wp = sp.worldPos[ei][v];
        if (parentDef < 0) {
          mk.positions[v] = wp;
        } else {
          mk.positions[v] = {(wp.X - boxX0) / boxW, (wp.Y - boxY0) / boxH};
        }
      }
      meshKfs.push_back(std::move(mk));
    }

    uint8_t dFlag = moc3_native::kFlagIsDoubleSided;
    if (lp.meta.blendMode == LayerBlendMode::LinearDodge ||
        lp.meta.blendMode == LayerBlendMode::Glow ||
        lp.meta.blendMode == LayerBlendMode::Screen) {
      dFlag |= moc3_native::kFlagBlendAdditive;
    } else if (lp.meta.blendMode == LayerBlendMode::Multiply ||
               lp.meta.blendMode == LayerBlendMode::ColorBurn ||
               lp.meta.blendMode == LayerBlendMode::LinearBurn) {
      dFlag |= moc3_native::kFlagBlendMultiplicative;
    }

    ep.exportedMeshIdx = builder.AddArtMesh(
        lp.meta.id, partIdx, parentDef, ep.atlasRect.page, dFlag,
        ep.uvsTopDown, ep.indices, {}, meshBinding, meshKfs);
  }

  // Wire clipping masks after all ArtMeshes have assigned indices
  int maskLinkCount = 0;
  for (size_t ei = 0; ei < eParts.size(); ++ei) {
    const auto& lp = parts_[eParts[ei].engineIdx];
    if (lp.clipByIndex >= 0) {
      auto mit = engineIdxToExportIdx.find(static_cast<size_t>(lp.clipByIndex));
      if (mit != engineIdxToExportIdx.end()) {
        const int maskMeshIdx = eParts[mit->second].exportedMeshIdx;
        if (maskMeshIdx >= 0 && eParts[ei].exportedMeshIdx >= 0) {
          builder.SetArtMeshMasks(eParts[ei].exportedMeshIdx, {maskMeshIdx});
          maskLinkCount++;
        }
      }
    }
  }

  // Restore live engine state
  uiParams_ = savedUiParams;
  forceFullDeform_ = true;
  if (savedHasDeformed) {
    UpdateFrameDeformation(savedLastDeformed, fTimeSec_, active9Axis, false);
  }
  forceFullDeform_ = savedForceFull;

  // 6. Serialize .moc3 binary!
  std::vector<uint8_t> mocBytes;
  std::string buildErr;
  if (!builder.Build(mocBytes, buildErr)) {
    if (outError) *outError = "MOC3_BUILD_FAILED: " + buildErr;
    return false;
  }
  {
    std::ofstream mfs(mocPath, std::ios::binary | std::ios::trunc);
    if (!mfs) {
      if (outError) *outError = "MOC3_WRITE_FAILED";
      return false;
    }
    mfs.write(reinterpret_cast<const char*>(mocBytes.data()), static_cast<std::streamsize>(mocBytes.size()));
    if (!mfs.good()) {
      if (outError) *outError = "MOC3_WRITE_IO_ERROR";
      return false;
    }
  }

  // Self-verify round-trip with our Zero-DLL NativeMoc3Model parser!
  moc3_native::NativeMoc3Model verifyModel;
  std::string verifyErr;
  if (!verifyModel.LoadFromMemory(mocBytes.data(), mocBytes.size(), verifyErr)) {
    if (outError) *outError = "MOC3_SELF_VERIFY_FAILED: " + verifyErr;
    return false;
  }

  // 7. Write .physics3.json
  bool hasPhys3 = false;
  if (options.includePhysics && !usedPhysicsOutputs.empty()) {
    const auto physDoc = BuildPhysics3Json(usedPhysicsOutputs);
    std::ofstream pfs(physics3Path, std::ios::binary | std::ios::trunc);
    pfs << physDoc.dump(2) << "\n";
    hasPhys3 = pfs.good();
  }

  // 8. Write expressions/*.exp3.json
  nlohmann::json expList = nlohmann::json::array();
  if (options.includeExpressions) {
    for (const auto& ep : manifest_.expressions) {
      if (ep.id == "default") continue;
      nlohmann::json paramsArr = nlohmann::json::array();
      for (const auto& [k, op] : ep.rawParams) {
        if (!paramIdxById.count(k)) continue;
        const char* bStr = op.blend == ExpressionBlendMode::Add
                               ? "Add"
                               : (op.blend == ExpressionBlendMode::Multiply ? "Multiply" : "Overwrite");
        paramsArr.push_back({{"Id", k}, {"Value", op.value}, {"Blend", bStr}});
      }
      if (paramsArr.empty()) continue;
      const std::string expFile = SanitizeExportId(ep.id, "expr") + ".exp3.json";
      nlohmann::json expDoc = {
          {"Type", "Live2D Expression"},
          {"FadeInTime", 0.25f},
          {"FadeOutTime", 0.25f},
          {"Parameters", paramsArr},
      };
      std::ofstream efs(exprDir / expFile, std::ios::binary | std::ios::trunc);
      efs << expDoc.dump(2) << "\n";
      expList.push_back({{"Name", ep.name}, {"File", "expressions/" + expFile}});
    }
  }

  // 9. Write .cdi3.json (Display Info for VTube Studio)
  bool hasCdi3 = false;
  if (options.includeCdi) {
    nlohmann::json cdiParams = nlohmann::json::array();
    for (const auto& ps : GetCanonicalExportParams()) {
      cdiParams.push_back({
          {"Id", ps.id},
          {"GroupId", ""},
          {"Name", ps.nameZh + " (" + ps.nameEn + ")"},
      });
    }
    nlohmann::json cdiParts = nlohmann::json::array({
        {{"Id", "PartRoot"}, {"Name", modelName}},
        {{"Id", "PartHead"}, {"Name", "头部 (Head)"}},
        {{"Id", "PartFace"}, {"Name", "五官 (Face)"}},
        {{"Id", "PartHair"}, {"Name", "头发 (Hair)"}},
        {{"Id", "PartBody"}, {"Name", "身体 (Body)"}},
        {{"Id", "PartAccessory"}, {"Name", "饰品 (Accessory)"}},
    });
    nlohmann::json cdiDoc = {
        {"Version", 3},
        {"Parameters", cdiParams},
        {"ParameterGroups", nlohmann::json::array()},
        {"Parts", cdiParts},
    };
    std::ofstream cfs(cdi3Path, std::ios::binary | std::ios::trunc);
    cfs << cdiDoc.dump(2) << "\n";
    hasCdi3 = cfs.good();
  }

  // 10. Write .model3.json
  nlohmann::json fileRefs = {
      {"Moc", modelId + ".moc3"},
      {"Textures", relTextures},
  };
  if (hasPhys3) fileRefs["Physics"] = modelId + ".physics3.json";
  if (hasCdi3) fileRefs["DisplayInfo"] = modelId + ".cdi3.json";
  if (!expList.empty()) fileRefs["Expressions"] = expList;

  nlohmann::json model3Doc = {
      {"Version", 3},
      {"FileReferences", fileRefs},
      {"Groups", {
          {{"Target", "Parameter"}, {"Name", "EyeBlink"}, {"Ids", {"ParamEyeLOpen", "ParamEyeROpen"}}},
          {{"Target", "Parameter"}, {"Name", "LipSync"}, {"Ids", {"ParamMouthOpenY"}}},
      }},
  };
  {
    std::ofstream m3fs(model3Path, std::ios::binary | std::ios::trunc);
    if (!m3fs) {
      if (outError) *outError = "MODEL3_JSON_WRITE_FAILED";
      return false;
    }
    m3fs << model3Doc.dump(2) << "\n";
  }

  if (outReport) {
    *outReport = {
        {"ok", true},
        {"mode", "langrig-to-moc3-v3"},
        {"mocVersion", 3},
        {"modelId", modelId},
        {"modelName", modelName},
        {"outDir", outDir.string()},
        {"moc3Path", mocPath.string()},
        {"model3Path", model3Path.string()},
        {"physics3Path", hasPhys3 ? physics3Path.string() : ""},
        {"cdi3Path", hasCdi3 ? cdi3Path.string() : ""},
        {"moc3Bytes", static_cast<uint64_t>(mocBytes.size())},
        {"textureCount", static_cast<int>(relTextures.size())},
        {"atlasSize", atlasSize},
        {"artMeshCount", static_cast<int>(eParts.size())},
        {"warpDeformerCount", warpCount},
        {"maskLinks", maskLinkCount},
        {"parameterCount", static_cast<int>(paramIdxById.size())},
        {"physicsGroups", static_cast<int>(usedPhysicsOutputs.size())},
        {"expressionsExported", static_cast<int>(expList.size())},
        {"head9AxisBaked", active9Axis},
        {"selfVerified", true},
    };
  }
  return true;
}

}  // namespace langrig
