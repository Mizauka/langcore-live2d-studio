/**
 * ABI-compatible C declarations for Live2D Cubism Core 5 (5-r.4 / 5-r.5).
 *
 * When the user places the official Live2D Cubism SDK for Native `Core/` folder under
 * `native/third_party/Core/` (or passes `-DCUBISM_CORE_DIR=...`), CMake uses Live2D's
 * official `Core/include/Live2DCubismCore.h` and `Live2DCubismCore_MD.lib` directly.
 *
 * When building before `Core/` is present (or in dynamic DLL mode), this header provides
 * the exact C ABI declarations backed by `LoadLibraryW(L"Live2DCubismCore.dll")` in
 * `cubism_core_loader.cpp` — zero WASM, 100% native x64 C ABI.
 */
#pragma once

#if defined(__cplusplus)
extern "C" {
#endif

/* -------- Memory Alignments -------- */
enum {
  csmAlignofMoc = 64,
  csmAlignofModel = 16
};

/* -------- Bitmasks: Constant Drawable Flags -------- */
enum {
  csmBlendAdditive = 1 << 0,
  csmBlendMultiplicative = 1 << 1,
  csmIsDoubleSided = 1 << 2,
  csmIsInvertedMask = 1 << 3
};

/* -------- Bitmasks: Dynamic Drawable Flags -------- */
enum {
  csmIsVisible = 1 << 0,
  csmVisibilityDidChange = 1 << 1,
  csmOpacityDidChange = 1 << 2,
  csmDrawOrderDidChange = 1 << 3,
  csmRenderOrderDidChange = 1 << 4,
  csmVertexPositionsDidChange = 1 << 5,
  csmBlendColorDidChange = 1 << 6
};

/* -------- Cubism 5.3 Color & Alpha Blend Types -------- */
enum {
  csmColorBlendType_Normal = 0,
  csmColorBlendType_AddCompatible = 1,
  csmColorBlendType_MultiplyCompatible = 2,
  csmColorBlendType_Add = 3,
  csmColorBlendType_AddGlow = 4,
  csmColorBlendType_Darken = 5,
  csmColorBlendType_Multiply = 6,
  csmColorBlendType_ColorBurn = 7,
  csmColorBlendType_LinearBurn = 8,
  csmColorBlendType_Lighten = 9,
  csmColorBlendType_Screen = 10,
  csmColorBlendType_ColorDodge = 11,
  csmColorBlendType_Overlay = 12,
  csmColorBlendType_SoftLight = 13,
  csmColorBlendType_HardLight = 14,
  csmColorBlendType_LinearLight = 15,
  csmColorBlendType_Hue = 16,
  csmColorBlendType_Color = 17
};

enum {
  csmAlphaBlendType_Over = 0,
  csmAlphaBlendType_Atop = 1,
  csmAlphaBlendType_Out = 2,
  csmAlphaBlendType_ConjointOver = 3,
  csmAlphaBlendType_DisjointOver = 4
};

/* -------- Parameter Types -------- */
typedef int csmParameterType;
enum {
  csmParameterType_Normal = 0,
  csmParameterType_BlendShape = 1
};

/* -------- Basic Types -------- */
typedef struct csmMoc csmMoc;
typedef struct csmModel csmModel;
typedef unsigned int csmVersion;
typedef unsigned int csmMocVersion;
typedef unsigned char csmFlags;

enum {
  csmMocVersion_Unknown = 0,
  csmMocVersion_30 = 1,
  csmMocVersion_33 = 2,
  csmMocVersion_40 = 3,
  csmMocVersion_42 = 4,
  csmMocVersion_50 = 5,
  csmMocVersion_53 = 6
};

typedef struct csmVector2 {
  float X;
  float Y;
} csmVector2;

typedef struct csmVector4 {
  float X;
  float Y;
  float Z;
  float W;
} csmVector4;

typedef void (*csmLogFunction)(const char* message);

/* -------- Version & Logging -------- */
csmVersion csmGetVersion(void);
csmMocVersion csmGetLatestMocVersion(void);
csmMocVersion csmGetMocVersion(const void* address, const unsigned int size);
int csmHasMocConsistency(void* address, const unsigned int size);
csmLogFunction csmGetLogFunction(void);
void csmSetLogFunction(csmLogFunction handler);

/* -------- Moc & Model Lifecycle -------- */
csmMoc* csmReviveMocInPlace(void* address, const unsigned int size);
unsigned int csmGetSizeofModel(const csmMoc* moc);
csmModel* csmInitializeModelInPlace(const csmMoc* moc, void* address, const unsigned int size);
void csmUpdateModel(csmModel* model);

/* -------- Canvas -------- */
void csmReadCanvasInfo(
    const csmModel* model,
    csmVector2* outSizeInPixels,
    csmVector2* outOriginInPixels,
    float* outPixelsPerUnit);

/* -------- Parameters -------- */
int csmGetParameterCount(const csmModel* model);
const char** csmGetParameterIds(const csmModel* model);
const csmParameterType* csmGetParameterTypes(const csmModel* model);
const float* csmGetParameterMinimumValues(const csmModel* model);
const float* csmGetParameterMaximumValues(const csmModel* model);
const float* csmGetParameterDefaultValues(const csmModel* model);
float* csmGetParameterValues(csmModel* model);
const int* csmGetParameterRepeats(const csmModel* model);
const int* csmGetParameterKeyCounts(const csmModel* model);
const float** csmGetParameterKeyValues(const csmModel* model);

/* -------- Parts -------- */
int csmGetPartCount(const csmModel* model);
const char** csmGetPartIds(const csmModel* model);
float* csmGetPartOpacities(csmModel* model);
const int* csmGetPartParentPartIndices(const csmModel* model);
const int* csmGetPartOffscreenIndices(const csmModel* model);

/* -------- Drawables -------- */
int csmGetDrawableCount(const csmModel* model);
const char** csmGetDrawableIds(const csmModel* model);
const csmFlags* csmGetDrawableConstantFlags(const csmModel* model);
const csmFlags* csmGetDrawableDynamicFlags(const csmModel* model);
const int* csmGetDrawableTextureIndices(const csmModel* model);
const int* csmGetDrawableDrawOrders(const csmModel* model);
const int* csmGetRenderOrders(const csmModel* model);
const float* csmGetDrawableOpacities(const csmModel* model);
const int* csmGetDrawableMaskCounts(const csmModel* model);
const int** csmGetDrawableMasks(const csmModel* model);
const int* csmGetDrawableVertexCounts(const csmModel* model);
const csmVector2** csmGetDrawableVertexPositions(const csmModel* model);
const csmVector2** csmGetDrawableVertexUvs(const csmModel* model);
const int* csmGetDrawableIndexCounts(const csmModel* model);
const unsigned short** csmGetDrawableIndices(const csmModel* model);
const csmVector4* csmGetDrawableMultiplyColors(const csmModel* model);
const csmVector4* csmGetDrawableScreenColors(const csmModel* model);
const int* csmGetDrawableParentPartIndices(const csmModel* model);
const int* csmGetDrawableBlendModes(const csmModel* model);
void csmResetDrawableDynamicFlags(csmModel* model);

/* -------- Offscreens (Cubism 5.3+) -------- */
int csmGetOffscreenCount(const csmModel* model);
const float* csmGetOffscreenOpacities(const csmModel* model);
const int* csmGetOffscreenOwnerIndices(const csmModel* model);
const csmVector4* csmGetOffscreenMultiplyColors(const csmModel* model);
const csmVector4* csmGetOffscreenScreenColors(const csmModel* model);
const int* csmGetOffscreenBlendModes(const csmModel* model);
const csmFlags* csmGetOffscreenConstantFlags(const csmModel* model);
const int** csmGetOffscreenMasks(const csmModel* model);
const int* csmGetOffscreenMaskCounts(const csmModel* model);

#if defined(__cplusplus)
}
#endif
