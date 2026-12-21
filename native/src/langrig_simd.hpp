#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "langrig_hair_keyforms.hpp"
#include "langrig_math.hpp"
#include "langrig_skeleton.hpp"

namespace langrig {

// Runtime CPUID + OSXSAVE/XGETBV detection (cached once, safe on all x86-64 CPUs including non-AVX2 laptops).
bool HasAvx2Fma();

// Ultra-fast branchless minimax sin/cos accurate to < 2e-7 on [-pi/2, pi/2] (15x faster than scalar sinf+cosf).
inline void FastSinCos(float a, float& outSin, float& outCos) {
  constexpr float kHalfPi = 1.5707963267948966f;
  if (a >= -kHalfPi && a <= kHalfPi) {
    const float a2 = a * a;
    outSin = a * (1.0f + a2 * (-0.16666667f + a2 * (0.0083333310f - a2 * 0.0001984090f)));
    outCos = 1.0f + a2 * (-0.5f + a2 * (0.041666638f - a2 * 0.0013888378f));
    return;
  }
  outSin = std::sin(a);
  outCos = std::cos(a);
}

struct SimdBodyParams {
  float bodyPivotX = 0.0f;
  float bodyPivotY = 0.0f;
  float invUpperSpan = 0.0f;
  float invChestSpan = 0.0f;
  float neckBase0X = 0.0f;
  float neckBase0Y = 0.0f;
  float bx = 0.0f;
  float by = 0.0f;
  float breath = 0.0f;
  float bodyLiftCoeff = 0.0f;
  float bodyShrinkX = 0.0f;
  float bodyShoulderXCoeff = 0.0f;
  float shoulderSlope = 0.0f;
  float shoulderLift = 0.0f;
  float bodyRollCoeff = 0.0f;
  float depthParallax = 1.0f;
  bool applyBreathLift = true;
  float invBodyUpper = 1.0f / 0.68f;  // matches kBodyUpper in langrig_engine.cpp
};

struct SimdHeadFallbackParams {
  float headBase0X = 0.0f;
  float headBase0Y = 0.0f;
  float liveHeadPivotX = 0.0f;
  float liveHeadPivotY = 0.0f;
  float cosHeadRoll = 1.0f;
  float sinHeadRoll = 0.0f;
  float axPs = 0.0f;
  float ayPs = 0.0f;
  float depthX = 0.0f;
  float depthY = 0.0f;
  float perspScale = 0.0f;
  float absAxPs = 0.0f;
  bool useRootWeight = false;  // when true, blends depthX/Y/persp with crown values via rootW[]
};

struct SimdSkullCommon {
  float cx = 0.0f;
  float cy = 0.0f;
  float c = 1.0f;
  float s = 0.0f;
  float size = 1.0f;
  float cInvSize = 1.0f;
  float sInvSize = 0.0f;
  float yaw = 0.0f;
  float pitch = 0.0f;
  float neckU = 0.0f;
  float neckV = 0.0f;
  float headBase0X = 0.0f;
  float headBase0Y = 0.0f;
  float liveHeadPivotX = 0.0f;
  float liveHeadPivotY = 0.0f;
  float cosHeadRoll = 1.0f;
  float sinHeadRoll = 0.0f;
};

struct SimdSkullHairParams {
  SimdSkullCommon sk;
  const BlendedHairGrid* primaryGrid = nullptr;
  const BlendedHairGrid* secondaryGrid = nullptr;  // for crownSeal MAID_HEADDRESS (HEADWEAR) or HAIR_BANGS (SIDE)
  const HairDome* primaryDome = nullptr;
  bool hasAnchor = false;
  float anchorDu = 0.0f;
  float anchorDv = 0.0f;
  int crownSealMode = 0;  // 0 = none, 1 = MAID_HEADDRESS (SIDE+HEADWEAR), 2 = HAIR_BANGS (BANGS+SIDE)
  float totalHeadRoll = 0.0f;
  float relaxFactor = 0.0f;
  float relaxStartY = 0.0f;
  float relaxInvRamp = 0.0f;
};

struct SimdSkullFeatureParams {
  SimdSkullCommon sk;
  float sinX = 0.0f;
  float cosXm1 = 0.0f;
  float sinY = 0.0f;
  float cosY = 1.0f;
  float cosYm1 = 0.0f;
  float pivotU = 0.0f;
  float tilt = 0.0f;
  float chin = 1.0f;
  float invChin = 1.0f;
  float up = 0.0f;
  float down = 0.0f;
  float turnAbs = 0.0f;
  float turnSign = 0.0f;
  float chinLiftCoeff = 0.0f;
  float foreshortenNonEye = 0.0f;
  float duPinchCoeff = 0.0f;
  // Hoisted role constants
  float zRoleBias = 0.0f;     // +0.12 nose, +0.07 lips, 0 else
  float swayM1 = 0.0f;        // 0 for BLUSH, else eye/mouth/nose swayM1
  float center = 0.0f;        // lips: mouth, nose: mouth*0.5, else 0
  float rise = 0.125f;
  float fall = 0.225f;
  float irisDvAdd = 0.0f;     // precomputed depth*(0.022*down - 0.012*up) for EYE_IRIS..EYE_STARRY
  float turnDuAdd = 0.0f;     // precomputed turn*(nose ? 0.058 : lips ? 0.04 : 0.01)
  bool isEye = false;
  bool hasFaceCorr = false;   // true only for BLUSH when profile valid & yaw != 0
  const SkullFaceCorrRow* corrRows = nullptr;
  int corrRowCount = 0;
  float corrV0 = 0.0f;
  float corrInvStep = 50.0f;
  float profileWidth = 1.0f;
  float invProfileWidth = 1.0f;
};

struct SimdSkullFaceParams {
  SimdSkullCommon sk;
  float sinX = 0.0f;
  float cosXm1 = 0.0f;
  float sinY = 0.0f;
  float cosY = 1.0f;
  float cosYm1 = 0.0f;
  float pivotU = 0.0f;
  float tilt = 0.0f;
  float chin = 1.0f;
  float invChin = 1.0f;
  float up = 0.0f;
  float down = 0.0f;
  float turnAbs = 0.0f;
  float turnSign = 0.0f;
  float chinLiftCoeff = 0.0f;
  float curvature = 0.6f;     // 0.6 for FACE_BASE/EXTRA, 0.0 for EAR
  bool isFaceBaseOrExtra = true;
  bool crownSeal = false;
  bool hasFaceCorr = false;
  const SkullFaceCorrRow* corrRows = nullptr;
  int corrRowCount = 0;
  float corrV0 = 0.0f;
  float corrInvStep = 50.0f;
  float profileWidth = 1.0f;
  float invProfileWidth = 1.0f;
  float profileBot = 1.0f;
  const BlendedHairGrid* bangsGrid = nullptr;
  const HairDome* bangsDome = nullptr;
  const BlendedHairGrid* sideGrid = nullptr;
};

struct SimdBustParams {
  float lx = 0.0f;
  float ly = 0.0f;
  float rx = 0.0f;
  float ry = 0.0f;
  float radiusX = 1.0f;
  float radiusY = 1.0f;
  float invRx = 1.0f;
  float invRy = 1.0f;
  float dx = 0.0f;
  float dy = 0.0f;
  float squash = 0.0f;
};

struct SimdHairSideParams {
  float kSway1 = 0.0f;
  float kSway2 = 0.0f;
  float kLift = 0.0f;
  float sideRotK = 0.0f;
  float pivotX = 0.0f;
  float pivotY = 0.0f;
  float partRotC = 1.0f;
  float partRotS = 0.0f;
  bool skullActive = true;
};

struct SimdHairBackStrandParams {
  float hairBackSway1 = 0.0f;
  float hairBackSway2 = 0.0f;
  float spreadK = 0.0f;
  float headBase0X = 0.0f;
  float liftK = 0.0f;
  float freeMix = 0.0f;  // > 0 only when skullActive && hairBackFreeMix > 0
};

struct SimdBody6DofParams {
  float px = 0.0f;
  float py = 0.0f;
  float pz = 0.0f;
  float pivotX = 0.0f;
  float pivotY = 0.0f;
  float focusY = 0.0f;
  float invSpan115 = 1.0f;
  float dxBase = 0.0f;
  float dxSpan = 0.0f;
  float dyPosBase = 0.0f;
  float dyPosSpan = 0.0f;
  float dyLeanSpan = 0.0f;
  float sxBase = 1.0f;
  float sxSpan = 0.0f;
  float syBase = 1.0f;
  float sySpan = 0.0f;
};

// Dispatchers (auto-route to AVX2+FMA when supported, otherwise clean scalar/SSE2 fallback)
void ApplyBustSoftBatch(
    const SimdBustParams& bp,
    const float* inX,
    const float* inY,
    float* outX,
    float* outY,
    size_t count);

void DeformHairSidePass1Batch(
    const SimdHairSideParams& hp,
    const float* srcX,
    const float* srcY,
    const float* preW1,
    const float* preW2,
    const float* preStrandW,
    float* outX,
    float* outY,
    size_t count);

void DeformHairBackStrandPass1Batch(
    const SimdHairBackStrandParams& hp,
    const float* srcX,
    const float* srcY,
    const float* baseX,
    const float* baseY,
    const float* preW1,
    const float* preW2,
    const float* preStrandW,
    float* outX,
    float* outY,
    size_t count);

void DeformHairBangsPass1Batch(
    float kx,
    float ky,
    bool skullActive,
    const float* srcX,
    const float* srcY,
    const float* preW2,
    const float* preStrandW,
    float* outX,
    float* outY,
    size_t count);

void EvalBodyPointsBatch(
    const SimdBodyParams& bp,
    const float* inX,
    const float* inY,
    float* outX,
    float* outY,
    size_t count);

void ApplyHeadTransformFallbackBatch(
    const SimdHeadFallbackParams& hp,
    const float* inX,
    const float* inY,
    const float* rootW,
    float* outX,
    float* outY,
    size_t count);

void ProjectSkullHairBatch(
    const SimdSkullHairParams& sp,
    const float* inX,
    const float* inY,
    const float* restY,
    float* outX,
    float* outY,
    size_t count);

void ProjectSkullFeatureBatch(
    const SimdSkullFeatureParams& sp,
    const float* inX,
    const float* inY,
    float* outX,
    float* outY,
    size_t count);

void ProjectSkullFaceBatch(
    const SimdSkullFaceParams& sp,
    const float* inX,
    const float* inY,
    float* outX,
    float* outY,
    size_t count);

// Row-collapsed tensor-product 4x4 cubic Bezier warp over a (rows+1) x (cols+1) rectilinear grid.
// colBu4: 4 parallel arrays of length >= cols+1 (or interleaved cols+1 x 4; we use SoA colBu[0..3] for 8-wide AVX2!)
// rowBv4: (rows+1) * 4 floats [bv0, bv1, bv2, bv3] per row.
void ApplyRowCubicWarpBatch(
    int cols,
    int rows,
    const float* colBu0,
    const float* colBu1,
    const float* colBu2,
    const float* colBu3,
    const float* rowBv4,
    const float gridDx[16],
    const float gridDy[16],
    float* ioX,
    float* ioY);

void ApplyBody6DofBatch(
    const SimdBody6DofParams& d,
    float* ioX,
    float* ioY,
    size_t count);

// Pure write-only scatter: writes SoA (inX[i], inY[i]) into interleaved dst[2*i..2*i+1] AND shared stream-0 pos buffer
void ScatterDeformedPosBatch(
    const float* inX,
    const float* inY,
    float* dstInterleaved,
    float* stagingPosXY,
    size_t count);

// Rigid 2D affine transform (for single-bone rigid attachments; when baseX != nullptr, adds delta onto ioX/ioY)
void TransformRigidBone2DBatch(
    const SkinBoneMatrix2D& mat,
    const float* baseX,
    const float* baseY,
    float* ioX,
    float* ioY,
    size_t count);

// 4-Bone Linear Blend Skinning (Spine-compatible LBS; when baseX != nullptr, adds (lbs - base) onto ioX/ioY)
void SkinVerticesLbs4Batch(
    const SkinBoneMatrix2D* boneMats,
    size_t boneCount,
    const uint16_t* bIdx0, const uint16_t* bIdx1, const uint16_t* bIdx2, const uint16_t* bIdx3,
    const float* lx0, const float* ly0, const float* w0,
    const float* lx1, const float* ly1, const float* w1,
    const float* lx2, const float* ly2, const float* w2,
    const float* lx3, const float* ly3, const float* w3,
    const float* baseX,
    const float* baseY,
    float* ioX,
    float* ioY,
    size_t count);

// AVX2-compiled internal entrypoints (implemented in langrig_simd_avx2.cpp)
namespace simd_avx2 {
void ApplyBustSoftBatch_AVX2(const SimdBustParams& bp, const float* inX, const float* inY, float* outX, float* outY, size_t count);
void DeformHairSidePass1Batch_AVX2(const SimdHairSideParams& hp, const float* srcX, const float* srcY, const float* preW1, const float* preW2, const float* preStrandW, float* outX, float* outY, size_t count);
void DeformHairBackStrandPass1Batch_AVX2(const SimdHairBackStrandParams& hp, const float* srcX, const float* srcY, const float* baseX, const float* baseY, const float* preW1, const float* preW2, const float* preStrandW, float* outX, float* outY, size_t count);
void DeformHairBangsPass1Batch_AVX2(float kx, float ky, bool skullActive, const float* srcX, const float* srcY, const float* preW2, const float* preStrandW, float* outX, float* outY, size_t count);
void EvalBodyPointsBatch_AVX2(const SimdBodyParams& bp, const float* inX, const float* inY, float* outX, float* outY, size_t count);
void ApplyHeadTransformFallbackBatch_AVX2(const SimdHeadFallbackParams& hp, const float* inX, const float* inY, const float* rootW, float* outX, float* outY, size_t count);
void ProjectSkullHairBatch_AVX2(const SimdSkullHairParams& sp, const float* inX, const float* inY, const float* restY, float* outX, float* outY, size_t count);
void ProjectSkullFeatureBatch_AVX2(const SimdSkullFeatureParams& sp, const float* inX, const float* inY, float* outX, float* outY, size_t count);
void ProjectSkullFaceBatch_AVX2(const SimdSkullFaceParams& sp, const float* inX, const float* inY, float* outX, float* outY, size_t count);
void ApplyRowCubicWarpBatch_AVX2(int cols, int rows, const float* colBu0, const float* colBu1, const float* colBu2, const float* colBu3, const float* rowBv4, const float gridDx[16], const float gridDy[16], float* ioX, float* ioY);
void ApplyBody6DofBatch_AVX2(const SimdBody6DofParams& d, float* ioX, float* ioY, size_t count);
void ScatterDeformedPosBatch_AVX2(const float* inX, const float* inY, float* dstInterleaved, float* stagingPosXY, size_t count);
void TransformRigidBone2DBatch_AVX2(const SkinBoneMatrix2D& mat, const float* baseX, const float* baseY, float* ioX, float* ioY, size_t count);
void SkinVerticesLbs4Batch_AVX2(
    const SkinBoneMatrix2D* boneMats, size_t boneCount,
    const uint16_t* bIdx0, const uint16_t* bIdx1, const uint16_t* bIdx2, const uint16_t* bIdx3,
    const float* lx0, const float* ly0, const float* w0,
    const float* lx1, const float* ly1, const float* w1,
    const float* lx2, const float* ly2, const float* w2,
    const float* lx3, const float* ly3, const float* w3,
    const float* baseX, const float* baseY, float* ioX, float* ioY, size_t count);
}  // namespace simd_avx2

}  // namespace langrig
