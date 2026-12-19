#include "cubism_core_loader.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <filesystem>
#include <mutex>
#include <vector>

#include "Live2DCubismCore.hpp"

namespace fs = std::filesystem;

namespace qitide {

namespace {

std::string WideToUtf8(const std::wstring& w) {
  if (w.empty()) return {};
  int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  if (len <= 0) return {};
  std::string out(static_cast<size_t>(len), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
  return out;
}

CubismCoreStatus g_status;
std::mutex g_mutex;

}  // namespace

#if defined(QITIDE_HAS_OFFICIAL_CUBISM_CORE_LIB)

const CubismCoreStatus& CubismCoreLoader::EnsureLoaded(const std::wstring&) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (!g_status.loaded) {
    g_status.loaded = true;
    g_status.staticLinked = true;
    g_status.version = Live2D::Cubism::Core::csmGetVersion();
    g_status.dllPath = "Live2DCubismCore (linked via official SDK Core)";
    g_status.message = "Official Live2D Cubism Core C++ library active.";
  }
  return g_status;
}

const CubismCoreStatus& CubismCoreLoader::GetStatus() {
  return EnsureLoaded();
}

#else  // Dynamic runtime loader for Live2DCubismCore.dll

namespace {

HMODULE g_dll = nullptr;
Live2D::Cubism::Core::csmLogFunction g_fallbackLogger = nullptr;

// Fallback buffers when using a pre-5.3 (5-r.1 .. 5-r.4) Live2DCubismCore.dll that lacks offscreen / 5.3 blend exports.
std::vector<int32_t> g_fallbackNoOffscreenPartIndices;
std::vector<int32_t> g_fallbackDrawableBlendModes;
std::vector<int32_t> g_fallbackParameterRepeats;

struct CoreFnTable {
  using PFN_csmGetVersion = Live2D::Cubism::Core::csmVersion (*)();
  using PFN_csmGetLatestMocVersion = Live2D::Cubism::Core::csmMocVersion (*)();
  using PFN_csmGetMocVersion = Live2D::Cubism::Core::csmMocVersion (*)(const void*, uint32_t);
  using PFN_csmHasMocConsistency = int32_t (*)(void*, uint32_t);
  using PFN_csmGetLogFunction = Live2D::Cubism::Core::csmLogFunction (*)();
  using PFN_csmSetLogFunction = void (*)(Live2D::Cubism::Core::csmLogFunction);
  using PFN_csmReviveMocInPlace = Live2D::Cubism::Core::csmMoc* (*)(void*, uint32_t);
  using PFN_csmGetSizeofModel = uint32_t (*)(const Live2D::Cubism::Core::csmMoc*);
  using PFN_csmInitializeModelInPlace = Live2D::Cubism::Core::csmModel* (*)(const Live2D::Cubism::Core::csmMoc*, void*, uint32_t);
  using PFN_csmUpdateModel = void (*)(Live2D::Cubism::Core::csmModel*);
  using PFN_csmReadCanvasInfo = void (*)(const Live2D::Cubism::Core::csmModel*, Live2D::Cubism::Core::csmVector2*, Live2D::Cubism::Core::csmVector2*, float*);

  using PFN_Count = int32_t (*)(const Live2D::Cubism::Core::csmModel*);
  using PFN_Ids = const char** (*)(const Live2D::Cubism::Core::csmModel*);
  using PFN_ParamTypes = const Live2D::Cubism::Core::csmParameterType* (*)(const Live2D::Cubism::Core::csmModel*);
  using PFN_ConstFloats = const float* (*)(const Live2D::Cubism::Core::csmModel*);
  using PFN_MutFloats = float* (*)(Live2D::Cubism::Core::csmModel*);
  using PFN_ConstInts = const int32_t* (*)(const Live2D::Cubism::Core::csmModel*);
  using PFN_ConstFloatPtrs = const float** (*)(const Live2D::Cubism::Core::csmModel*);
  using PFN_ConstIntPtrs = const int32_t** (*)(const Live2D::Cubism::Core::csmModel*);
  using PFN_ConstFlags = const Live2D::Cubism::Core::csmFlags* (*)(const Live2D::Cubism::Core::csmModel*);
  using PFN_ConstVec2Ptrs = const Live2D::Cubism::Core::csmVector2** (*)(const Live2D::Cubism::Core::csmModel*);
  using PFN_ConstU16Ptrs = const uint16_t** (*)(const Live2D::Cubism::Core::csmModel*);
  using PFN_ConstVec4 = const Live2D::Cubism::Core::csmVector4* (*)(const Live2D::Cubism::Core::csmModel*);
  using PFN_ResetFlags = void (*)(Live2D::Cubism::Core::csmModel*);

  PFN_csmGetVersion GetVersion = nullptr;
  PFN_csmGetLatestMocVersion GetLatestMocVersion = nullptr;
  PFN_csmGetMocVersion GetMocVersion = nullptr;
  PFN_csmHasMocConsistency HasMocConsistency = nullptr;
  PFN_csmGetLogFunction GetLogFunction = nullptr;
  PFN_csmSetLogFunction SetLogFunction = nullptr;
  PFN_csmReviveMocInPlace ReviveMocInPlace = nullptr;
  PFN_csmGetSizeofModel GetSizeofModel = nullptr;
  PFN_csmInitializeModelInPlace InitializeModelInPlace = nullptr;
  PFN_csmUpdateModel UpdateModel = nullptr;
  PFN_csmReadCanvasInfo ReadCanvasInfo = nullptr;

  PFN_Count GetParameterCount = nullptr;
  PFN_Ids GetParameterIds = nullptr;
  PFN_ParamTypes GetParameterTypes = nullptr;
  PFN_ConstFloats GetParameterMinimumValues = nullptr;
  PFN_ConstFloats GetParameterMaximumValues = nullptr;
  PFN_ConstFloats GetParameterDefaultValues = nullptr;
  PFN_MutFloats GetParameterValues = nullptr;
  PFN_ConstInts GetParameterRepeats = nullptr;
  PFN_Count GetParameterKeyCounts_unused = nullptr;
  PFN_ConstInts GetParameterKeyCounts = nullptr;
  PFN_ConstFloatPtrs GetParameterKeyValues = nullptr;

  PFN_Count GetPartCount = nullptr;
  PFN_Ids GetPartIds = nullptr;
  PFN_MutFloats GetPartOpacities = nullptr;
  PFN_ConstInts GetPartParentPartIndices = nullptr;
  PFN_ConstInts GetPartOffscreenIndices = nullptr;

  PFN_Count GetDrawableCount = nullptr;
  PFN_Ids GetDrawableIds = nullptr;
  PFN_ConstFlags GetDrawableConstantFlags = nullptr;
  PFN_ConstFlags GetDrawableDynamicFlags = nullptr;
  PFN_ConstInts GetDrawableTextureIndices = nullptr;
  PFN_ConstInts GetDrawableDrawOrders = nullptr;
  PFN_ConstInts GetRenderOrders = nullptr;
  PFN_ConstFloats GetDrawableOpacities = nullptr;
  PFN_ConstInts GetDrawableMaskCounts = nullptr;
  PFN_ConstIntPtrs GetDrawableMasks = nullptr;
  PFN_ConstInts GetDrawableVertexCounts = nullptr;
  PFN_ConstVec2Ptrs GetDrawableVertexPositions = nullptr;
  PFN_ConstVec2Ptrs GetDrawableVertexUvs = nullptr;
  PFN_ConstInts GetDrawableIndexCounts = nullptr;
  PFN_ConstU16Ptrs GetDrawableIndices = nullptr;
  PFN_ConstVec4 GetDrawableMultiplyColors = nullptr;
  PFN_ConstVec4 GetDrawableScreenColors = nullptr;
  PFN_ConstInts GetDrawableParentPartIndices = nullptr;
  PFN_ConstInts GetDrawableBlendModes = nullptr;
  PFN_ResetFlags ResetDrawableDynamicFlags = nullptr;

  // Optional 5.3+ offscreen functions (gracefully fallback on 5.0-5.2 Core DLLs)
  PFN_Count GetOffscreenCount = nullptr;
  PFN_ConstFloats GetOffscreenOpacities = nullptr;
  PFN_ConstInts GetOffscreenOwnerIndices = nullptr;
  PFN_ConstVec4 GetOffscreenMultiplyColors = nullptr;
  PFN_ConstVec4 GetOffscreenScreenColors = nullptr;
  PFN_ConstInts GetOffscreenBlendModes = nullptr;
  PFN_ConstFlags GetOffscreenConstantFlags = nullptr;
  PFN_ConstIntPtrs GetOffscreenMasks = nullptr;
  PFN_ConstInts GetOffscreenMaskCounts = nullptr;
} F;

template <typename T>
bool BindSym(HMODULE mod, const char* name, T& out, bool required = true) {
  out = reinterpret_cast<T>(GetProcAddress(mod, name));
  return !required || (out != nullptr);
}

bool TryLoadDll(const fs::path& p) {
  std::error_code ec;
  if (!fs::is_regular_file(p, ec)) return false;
  HMODULE mod = LoadLibraryW(p.wstring().c_str());
  if (!mod) return false;

  bool ok = true;
  ok = ok && BindSym(mod, "csmGetVersion", F.GetVersion);
  ok = ok && BindSym(mod, "csmGetLatestMocVersion", F.GetLatestMocVersion);
  ok = ok && BindSym(mod, "csmGetMocVersion", F.GetMocVersion);
  ok = ok && BindSym(mod, "csmHasMocConsistency", F.HasMocConsistency);
  ok = ok && BindSym(mod, "csmGetLogFunction", F.GetLogFunction);
  ok = ok && BindSym(mod, "csmSetLogFunction", F.SetLogFunction);
  ok = ok && BindSym(mod, "csmReviveMocInPlace", F.ReviveMocInPlace);
  ok = ok && BindSym(mod, "csmGetSizeofModel", F.GetSizeofModel);
  ok = ok && BindSym(mod, "csmInitializeModelInPlace", F.InitializeModelInPlace);
  ok = ok && BindSym(mod, "csmUpdateModel", F.UpdateModel);
  ok = ok && BindSym(mod, "csmReadCanvasInfo", F.ReadCanvasInfo);

  ok = ok && BindSym(mod, "csmGetParameterCount", F.GetParameterCount);
  ok = ok && BindSym(mod, "csmGetParameterIds", F.GetParameterIds);
  ok = ok && BindSym(mod, "csmGetParameterTypes", F.GetParameterTypes);
  ok = ok && BindSym(mod, "csmGetParameterMinimumValues", F.GetParameterMinimumValues);
  ok = ok && BindSym(mod, "csmGetParameterMaximumValues", F.GetParameterMaximumValues);
  ok = ok && BindSym(mod, "csmGetParameterDefaultValues", F.GetParameterDefaultValues);
  ok = ok && BindSym(mod, "csmGetParameterValues", F.GetParameterValues);
  BindSym(mod, "csmGetParameterRepeats", F.GetParameterRepeats, false);
  BindSym(mod, "csmGetParameterKeyCounts", F.GetParameterKeyCounts, false);
  BindSym(mod, "csmGetParameterKeyValues", F.GetParameterKeyValues, false);

  ok = ok && BindSym(mod, "csmGetPartCount", F.GetPartCount);
  ok = ok && BindSym(mod, "csmGetPartIds", F.GetPartIds);
  ok = ok && BindSym(mod, "csmGetPartOpacities", F.GetPartOpacities);
  ok = ok && BindSym(mod, "csmGetPartParentPartIndices", F.GetPartParentPartIndices);
  BindSym(mod, "csmGetPartOffscreenIndices", F.GetPartOffscreenIndices, false);

  ok = ok && BindSym(mod, "csmGetDrawableCount", F.GetDrawableCount);
  ok = ok && BindSym(mod, "csmGetDrawableIds", F.GetDrawableIds);
  ok = ok && BindSym(mod, "csmGetDrawableConstantFlags", F.GetDrawableConstantFlags);
  ok = ok && BindSym(mod, "csmGetDrawableDynamicFlags", F.GetDrawableDynamicFlags);
  ok = ok && BindSym(mod, "csmGetDrawableTextureIndices", F.GetDrawableTextureIndices);
  ok = ok && BindSym(mod, "csmGetDrawableDrawOrders", F.GetDrawableDrawOrders);
  ok = ok && BindSym(mod, "csmGetRenderOrders", F.GetRenderOrders);
  ok = ok && BindSym(mod, "csmGetDrawableOpacities", F.GetDrawableOpacities);
  ok = ok && BindSym(mod, "csmGetDrawableMaskCounts", F.GetDrawableMaskCounts);
  ok = ok && BindSym(mod, "csmGetDrawableMasks", F.GetDrawableMasks);
  ok = ok && BindSym(mod, "csmGetDrawableVertexCounts", F.GetDrawableVertexCounts);
  ok = ok && BindSym(mod, "csmGetDrawableVertexPositions", F.GetDrawableVertexPositions);
  ok = ok && BindSym(mod, "csmGetDrawableVertexUvs", F.GetDrawableVertexUvs);
  ok = ok && BindSym(mod, "csmGetDrawableIndexCounts", F.GetDrawableIndexCounts);
  ok = ok && BindSym(mod, "csmGetDrawableIndices", F.GetDrawableIndices);
  ok = ok && BindSym(mod, "csmGetDrawableMultiplyColors", F.GetDrawableMultiplyColors);
  ok = ok && BindSym(mod, "csmGetDrawableScreenColors", F.GetDrawableScreenColors);
  ok = ok && BindSym(mod, "csmGetDrawableParentPartIndices", F.GetDrawableParentPartIndices);
  BindSym(mod, "csmGetDrawableBlendModes", F.GetDrawableBlendModes, false);
  ok = ok && BindSym(mod, "csmResetDrawableDynamicFlags", F.ResetDrawableDynamicFlags);

  BindSym(mod, "csmGetOffscreenCount", F.GetOffscreenCount, false);
  BindSym(mod, "csmGetOffscreenOpacities", F.GetOffscreenOpacities, false);
  BindSym(mod, "csmGetOffscreenOwnerIndices", F.GetOffscreenOwnerIndices, false);
  BindSym(mod, "csmGetOffscreenMultiplyColors", F.GetOffscreenMultiplyColors, false);
  BindSym(mod, "csmGetOffscreenScreenColors", F.GetOffscreenScreenColors, false);
  BindSym(mod, "csmGetOffscreenBlendModes", F.GetOffscreenBlendModes, false);
  BindSym(mod, "csmGetOffscreenConstantFlags", F.GetOffscreenConstantFlags, false);
  BindSym(mod, "csmGetOffscreenMasks", F.GetOffscreenMasks, false);
  BindSym(mod, "csmGetOffscreenMaskCounts", F.GetOffscreenMaskCounts, false);

  if (!ok) {
    FreeLibrary(mod);
    F = {};
    return false;
  }

  g_dll = mod;
  if (g_fallbackLogger && F.SetLogFunction) {
    F.SetLogFunction(g_fallbackLogger);
  }
  return true;
}

}  // namespace

const CubismCoreStatus& CubismCoreLoader::EnsureLoaded(const std::wstring& exeDir) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_status.loaded) return g_status;

  std::vector<fs::path> candidates;
  wchar_t envBuf[1024] = {};
  if (GetEnvironmentVariableW(L"CUBISM_CORE_DLL", envBuf, 1024) > 0) {
    candidates.emplace_back(envBuf);
  }
  fs::path base = exeDir.empty() ? fs::current_path() : fs::path(exeDir);
  candidates.push_back(base / L"Live2DCubismCore.dll");
  candidates.push_back(base / L"Core" / L"dll" / L"windows" / L"x86_64" / L"Live2DCubismCore.dll");
  candidates.push_back(base.parent_path() / L"third_party" / L"Core" / L"dll" / L"windows" / L"x86_64" / L"Live2DCubismCore.dll");
  candidates.push_back(base.parent_path().parent_path() / L"third_party" / L"Core" / L"dll" / L"windows" / L"x86_64" / L"Live2DCubismCore.dll");
  candidates.push_back(base.parent_path().parent_path() / L"native" / L"third_party" / L"Core" / L"dll" / L"windows" / L"x86_64" / L"Live2DCubismCore.dll");
  candidates.push_back(base.parent_path().parent_path() / L"native" / L"third_party" / L"CubismSdkForNative" / L"Core" / L"dll" / L"windows" / L"x86_64" / L"Live2DCubismCore.dll");

  for (const auto& c : candidates) {
    if (TryLoadDll(c)) {
      g_status.loaded = true;
      g_status.staticLinked = false;
      g_status.version = F.GetVersion ? F.GetVersion() : 0;
      g_status.dllPath = WideToUtf8(fs::weakly_canonical(c).wstring());
      g_status.message = "Loaded Live2DCubismCore.dll dynamically.";
      return g_status;
    }
  }

  g_status.loaded = false;
  g_status.staticLinked = false;
  g_status.version = 0;
  g_status.dllPath.clear();
  g_status.message =
      "Waiting for Live2DCubismCore: place CubismSdkForNative-5/Core into native/third_party/Core "
      "(or drop Live2DCubismCore.dll next to QiTideNativeStudio.exe).";
  return g_status;
}

const CubismCoreStatus& CubismCoreLoader::GetStatus() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_status;
}

#endif  // QITIDE_HAS_OFFICIAL_CUBISM_CORE_LIB

}  // namespace qitide

#if !defined(QITIDE_HAS_OFFICIAL_CUBISM_CORE_LIB)

namespace Live2D { namespace Cubism { namespace Core {

extern "C" {

csmVersion csmGetVersion(void) { return qitide::F.GetVersion ? qitide::F.GetVersion() : 0; }
csmMocVersion csmGetLatestMocVersion(void) { return qitide::F.GetLatestMocVersion ? qitide::F.GetLatestMocVersion() : csmMocVersion_53; }
csmMocVersion csmGetMocVersion(const void* address, const uint32_t size) { return qitide::F.GetMocVersion ? qitide::F.GetMocVersion(address, size) : 0; }
int32_t csmHasMocConsistency(void* address, const uint32_t size) { return qitide::F.HasMocConsistency ? qitide::F.HasMocConsistency(address, size) : 0; }
csmLogFunction csmGetLogFunction(void) { return qitide::F.GetLogFunction ? qitide::F.GetLogFunction() : qitide::g_fallbackLogger; }
void csmSetLogFunction(csmLogFunction handler) {
  qitide::g_fallbackLogger = handler;
  if (qitide::F.SetLogFunction) qitide::F.SetLogFunction(handler);
}

csmMoc* csmReviveMocInPlace(void* address, const uint32_t size) { return qitide::F.ReviveMocInPlace ? qitide::F.ReviveMocInPlace(address, size) : nullptr; }
uint32_t csmGetSizeofModel(const csmMoc* moc) { return qitide::F.GetSizeofModel ? qitide::F.GetSizeofModel(moc) : 0; }
csmModel* csmInitializeModelInPlace(const csmMoc* moc, void* address, const uint32_t size) { return qitide::F.InitializeModelInPlace ? qitide::F.InitializeModelInPlace(moc, address, size) : nullptr; }
void csmUpdateModel(csmModel* model) { if (qitide::F.UpdateModel) qitide::F.UpdateModel(model); }

void csmReadCanvasInfo(const csmModel* model, csmVector2* outSizeInPixels, csmVector2* outOriginInPixels, float* outPixelsPerUnit) {
  if (qitide::F.ReadCanvasInfo) {
    qitide::F.ReadCanvasInfo(model, outSizeInPixels, outOriginInPixels, outPixelsPerUnit);
  } else {
    if (outSizeInPixels) *outSizeInPixels = {1.0f, 1.0f};
    if (outOriginInPixels) *outOriginInPixels = {0.0f, 0.0f};
    if (outPixelsPerUnit) *outPixelsPerUnit = 1.0f;
  }
}

int32_t csmGetParameterCount(const csmModel* model) { return qitide::F.GetParameterCount ? qitide::F.GetParameterCount(model) : 0; }
const char** csmGetParameterIds(const csmModel* model) { return qitide::F.GetParameterIds ? qitide::F.GetParameterIds(model) : nullptr; }
const csmParameterType* csmGetParameterTypes(const csmModel* model) { return qitide::F.GetParameterTypes ? qitide::F.GetParameterTypes(model) : nullptr; }
const float* csmGetParameterMinimumValues(const csmModel* model) { return qitide::F.GetParameterMinimumValues ? qitide::F.GetParameterMinimumValues(model) : nullptr; }
const float* csmGetParameterMaximumValues(const csmModel* model) { return qitide::F.GetParameterMaximumValues ? qitide::F.GetParameterMaximumValues(model) : nullptr; }
const float* csmGetParameterDefaultValues(const csmModel* model) { return qitide::F.GetParameterDefaultValues ? qitide::F.GetParameterDefaultValues(model) : nullptr; }
float* csmGetParameterValues(csmModel* model) { return qitide::F.GetParameterValues ? qitide::F.GetParameterValues(model) : nullptr; }
const int32_t* csmGetParameterRepeats(const csmModel* model) {
  if (qitide::F.GetParameterRepeats) return qitide::F.GetParameterRepeats(model);
  int32_t n = csmGetParameterCount(model);
  if (static_cast<int32_t>(qitide::g_fallbackParameterRepeats.size()) < n) {
    qitide::g_fallbackParameterRepeats.assign(static_cast<size_t>(n), 0);
  }
  return qitide::g_fallbackParameterRepeats.data();
}
const int32_t* csmGetParameterKeyCounts(const csmModel* model) { return qitide::F.GetParameterKeyCounts ? qitide::F.GetParameterKeyCounts(model) : nullptr; }
const float** csmGetParameterKeyValues(const csmModel* model) { return qitide::F.GetParameterKeyValues ? qitide::F.GetParameterKeyValues(model) : nullptr; }

int32_t csmGetPartCount(const csmModel* model) { return qitide::F.GetPartCount ? qitide::F.GetPartCount(model) : 0; }
const char** csmGetPartIds(const csmModel* model) { return qitide::F.GetPartIds ? qitide::F.GetPartIds(model) : nullptr; }
float* csmGetPartOpacities(csmModel* model) { return qitide::F.GetPartOpacities ? qitide::F.GetPartOpacities(model) : nullptr; }
const int32_t* csmGetPartParentPartIndices(const csmModel* model) { return qitide::F.GetPartParentPartIndices ? qitide::F.GetPartParentPartIndices(model) : nullptr; }
const int32_t* csmGetPartOffscreenIndices(const csmModel* model) {
  if (qitide::F.GetPartOffscreenIndices) return qitide::F.GetPartOffscreenIndices(model);
  int32_t n = csmGetPartCount(model);
  if (static_cast<int32_t>(qitide::g_fallbackNoOffscreenPartIndices.size()) < n) {
    qitide::g_fallbackNoOffscreenPartIndices.assign(static_cast<size_t>(n), -1);
  }
  return qitide::g_fallbackNoOffscreenPartIndices.data();
}

int32_t csmGetDrawableCount(const csmModel* model) { return qitide::F.GetDrawableCount ? qitide::F.GetDrawableCount(model) : 0; }
const char** csmGetDrawableIds(const csmModel* model) { return qitide::F.GetDrawableIds ? qitide::F.GetDrawableIds(model) : nullptr; }
const csmFlags* csmGetDrawableConstantFlags(const csmModel* model) { return qitide::F.GetDrawableConstantFlags ? qitide::F.GetDrawableConstantFlags(model) : nullptr; }
const csmFlags* csmGetDrawableDynamicFlags(const csmModel* model) { return qitide::F.GetDrawableDynamicFlags ? qitide::F.GetDrawableDynamicFlags(model) : nullptr; }
const int32_t* csmGetDrawableTextureIndices(const csmModel* model) { return qitide::F.GetDrawableTextureIndices ? qitide::F.GetDrawableTextureIndices(model) : nullptr; }
const int32_t* csmGetDrawableDrawOrders(const csmModel* model) { return qitide::F.GetDrawableDrawOrders ? qitide::F.GetDrawableDrawOrders(model) : nullptr; }
const int32_t* csmGetRenderOrders(const csmModel* model) { return qitide::F.GetRenderOrders ? qitide::F.GetRenderOrders(model) : nullptr; }
const float* csmGetDrawableOpacities(const csmModel* model) { return qitide::F.GetDrawableOpacities ? qitide::F.GetDrawableOpacities(model) : nullptr; }
const int32_t* csmGetDrawableMaskCounts(const csmModel* model) { return qitide::F.GetDrawableMaskCounts ? qitide::F.GetDrawableMaskCounts(model) : nullptr; }
const int32_t** csmGetDrawableMasks(const csmModel* model) { return qitide::F.GetDrawableMasks ? qitide::F.GetDrawableMasks(model) : nullptr; }
const int32_t* csmGetDrawableVertexCounts(const csmModel* model) { return qitide::F.GetDrawableVertexCounts ? qitide::F.GetDrawableVertexCounts(model) : nullptr; }
const csmVector2** csmGetDrawableVertexPositions(const csmModel* model) { return qitide::F.GetDrawableVertexPositions ? qitide::F.GetDrawableVertexPositions(model) : nullptr; }
const csmVector2** csmGetDrawableVertexUvs(const csmModel* model) { return qitide::F.GetDrawableVertexUvs ? qitide::F.GetDrawableVertexUvs(model) : nullptr; }
const int32_t* csmGetDrawableIndexCounts(const csmModel* model) { return qitide::F.GetDrawableIndexCounts ? qitide::F.GetDrawableIndexCounts(model) : nullptr; }
const uint16_t** csmGetDrawableIndices(const csmModel* model) { return qitide::F.GetDrawableIndices ? qitide::F.GetDrawableIndices(model) : nullptr; }
const csmVector4* csmGetDrawableMultiplyColors(const csmModel* model) { return qitide::F.GetDrawableMultiplyColors ? qitide::F.GetDrawableMultiplyColors(model) : nullptr; }
const csmVector4* csmGetDrawableScreenColors(const csmModel* model) { return qitide::F.GetDrawableScreenColors ? qitide::F.GetDrawableScreenColors(model) : nullptr; }
const int32_t* csmGetDrawableParentPartIndices(const csmModel* model) { return qitide::F.GetDrawableParentPartIndices ? qitide::F.GetDrawableParentPartIndices(model) : nullptr; }
const int32_t* csmGetDrawableBlendModes(const csmModel* model) {
  if (qitide::F.GetDrawableBlendModes) return qitide::F.GetDrawableBlendModes(model);
  int32_t n = csmGetDrawableCount(model);
  if (static_cast<int32_t>(qitide::g_fallbackDrawableBlendModes.size()) < n) {
    qitide::g_fallbackDrawableBlendModes.resize(static_cast<size_t>(n));
  }
  const csmFlags* flags = csmGetDrawableConstantFlags(model);
  for (int32_t i = 0; i < n; ++i) {
    int32_t mode = csmColorBlendType_Normal | (csmAlphaBlendType_Over << 8);
    if (flags) {
      if (flags[i] & csmBlendAdditive) mode = csmColorBlendType_AddCompatible;
      else if (flags[i] & csmBlendMultiplicative) mode = csmColorBlendType_MultiplyCompatible;
    }
    qitide::g_fallbackDrawableBlendModes[static_cast<size_t>(i)] = mode;
  }
  return qitide::g_fallbackDrawableBlendModes.data();
}
void csmResetDrawableDynamicFlags(csmModel* model) { if (qitide::F.ResetDrawableDynamicFlags) qitide::F.ResetDrawableDynamicFlags(model); }

int32_t csmGetOffscreenCount(const csmModel* model) { return qitide::F.GetOffscreenCount ? qitide::F.GetOffscreenCount(model) : 0; }
const float* csmGetOffscreenOpacities(const csmModel* model) { return qitide::F.GetOffscreenOpacities ? qitide::F.GetOffscreenOpacities(model) : nullptr; }
const int32_t* csmGetOffscreenOwnerIndices(const csmModel* model) { return qitide::F.GetOffscreenOwnerIndices ? qitide::F.GetOffscreenOwnerIndices(model) : nullptr; }
const csmVector4* csmGetOffscreenMultiplyColors(const csmModel* model) { return qitide::F.GetOffscreenMultiplyColors ? qitide::F.GetOffscreenMultiplyColors(model) : nullptr; }
const csmVector4* csmGetOffscreenScreenColors(const csmModel* model) { return qitide::F.GetOffscreenScreenColors ? qitide::F.GetOffscreenScreenColors(model) : nullptr; }
const int32_t* csmGetOffscreenBlendModes(const csmModel* model) { return qitide::F.GetOffscreenBlendModes ? qitide::F.GetOffscreenBlendModes(model) : nullptr; }
const csmFlags* csmGetOffscreenConstantFlags(const csmModel* model) { return qitide::F.GetOffscreenConstantFlags ? qitide::F.GetOffscreenConstantFlags(model) : nullptr; }
const int32_t** csmGetOffscreenMasks(const csmModel* model) { return qitide::F.GetOffscreenMasks ? qitide::F.GetOffscreenMasks(model) : nullptr; }
const int32_t* csmGetOffscreenMaskCounts(const csmModel* model) { return qitide::F.GetOffscreenMaskCounts ? qitide::F.GetOffscreenMaskCounts(model) : nullptr; }

}  // extern "C"

}}}  // namespace Live2D::Cubism::Core

#endif  // !QITIDE_HAS_OFFICIAL_CUBISM_CORE_LIB
