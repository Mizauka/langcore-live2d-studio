// Portable x64 CPUID dispatcher + clean scalar/SSE2 fallback kernels (zero AVX2 instructions in this TU).
#include "langrig_simd.hpp"

#include <algorithm>
#include <cmath>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#endif

namespace langrig {

bool HasAvx2Fma() {
  static const bool supported = []() -> bool {
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    int cpuInfo[4] = {0, 0, 0, 0};
    __cpuid(cpuInfo, 0);
    if (cpuInfo[0] < 7) return false;
    __cpuid(cpuInfo, 1);
    const bool osxsave = (cpuInfo[2] & (1 << 27)) != 0;
    const bool avx = (cpuInfo[2] & (1 << 28)) != 0;
    const bool fma = (cpuInfo[2] & (1 << 12)) != 0;
    if (!osxsave || !avx || !fma) return false;
    const unsigned long long xcr0 = _xgetbv(0);
    if ((xcr0 & 0x6ull) != 0x6ull) return false;  // OS must save XMM + YMM state
    __cpuidex(cpuInfo, 7, 0);
    const bool avx2 = (cpuInfo[1] & (1 << 5)) != 0;
    return avx2;
#else
    return false;
#endif
  }();
  return supported;
}

namespace {

inline float SmoothScalar(float t) {
  t = Clamp01(t);
  return t * t * (3.0f - 2.0f * t);
}

inline float EvalFaceCorrScalar(
    const SkullFaceCorrRow* corrRows,
    int corrRowCount,
    float corrV0,
    float corrInvStep,
    float profileWidth,
    float invProfileWidth,
    float u,
    float v,
    bool isFaceRole,
    bool crownSeal,
    bool isFaceBaseOrExtra,
    float profileBot) {
  const float ft = ClampF((v - corrV0) * corrInvStep, 0.0f, static_cast<float>(corrRowCount - 1));
  const int idx = std::min(corrRowCount - 2, static_cast<int>(ft));
  const float frac = ft - static_cast<float>(idx);
  const auto& a = corrRows[idx];
  const auto& b = corrRows[idx + 1];
  const float l0 = a.l0 + (b.l0 - a.l0) * frac;
  const float r0 = a.r0 + (b.r0 - a.r0) * frac;
  const float cL = a.cL + (b.cL - a.cL) * frac;
  const float cR = a.cR + (b.cR - a.cR) * frac;

  const float w0 = r0 - l0;
  const float t = (u - l0) / std::max(1e-3f, w0);
  float corr = cL * (1.0f - SmoothScalar(t * (1.0f / 0.65f))) + cR * SmoothScalar((t - 0.35f) * (1.0f / 0.65f));
  const float narrow = 1.0f - SmoothScalar((w0 * invProfileWidth - 0.25f) * (1.0f / 0.45f));
  if (narrow > 0.0f) {
    const float tu = (u - (l0 + r0) * 0.5f) / std::max(w0, 0.12f * profileWidth) + 0.5f;
    corr += (cL + (cR - cL) * SmoothScalar(tu) - corr) * narrow;
  }
  if (!isFaceRole) {
    const float outside = std::max({l0 - u, u - r0, 0.0f});
    corr *= (1.0f - SmoothScalar(outside * (1.0f / 0.6f))) * (1.0f - SmoothScalar((v - profileBot) * 2.0f));
  } else if (crownSeal && isFaceBaseOrExtra) {
    corr *= 1.0f - SmoothScalar((-1.15f - v) * (1.0f / 0.45f));
  }
  return corr;
}

}  // namespace

void EvalBodyPointsBatch(
    const SimdBodyParams& bp,
    const float* inX,
    const float* inY,
    float* outX,
    float* outY,
    size_t count) {
  if (count == 0) return;
  if (HasAvx2Fma()) {
    simd_avx2::EvalBodyPointsBatch_AVX2(bp, inX, inY, outX, outY, count);
    return;
  }
  const bool hasChest = bp.invChestSpan > 0.0f;
  const bool hasShrink = bp.bodyShrinkX > 0.0f;
  const bool hasRoll = std::fabs(bp.bodyRollCoeff) >= 1e-7f;
  const float bxMul = bp.bx * 16.0f * bp.depthParallax;
  const float byMul = bp.by * 8.5f;
  const float breathLift = bp.applyBreathLift ? (bp.breath * 7.2f) : 0.0f;

  for (size_t i = 0; i < count; ++i) {
    const float xIn = inX[i];
    const float yIn = inY[i];
    const float uw = ClampF((bp.bodyPivotY - yIn) * bp.invUpperSpan, 0.0f, 1.05f);
    float chest = 0.0f;
    float lift = byMul * uw;
    if (hasChest) {
      const float tc = Clamp01(1.0f - (yIn - bp.neckBase0Y) * bp.invChestSpan);
      chest = tc * tc * (3.0f - 2.0f * tc);
      const float tu = std::min(1.0f, uw * bp.invBodyUpper);
      const float upper = tu * tu * (3.0f - 2.0f * tu);
      lift = upper * bp.bodyLiftCoeff;
    }
    float nx = xIn + bxMul * uw * (1.0f - chest);
    float ny = yIn - lift * bp.depthParallax - breathLift * uw;
    if (hasShrink) {
      nx = bp.bodyPivotX + (nx - bp.bodyPivotX) * (1.0f - bp.bodyShrinkX * uw);
    }
    if (hasChest) {
      const float lateral = xIn - bp.neckBase0X;
      nx += chest * lateral * bp.bodyShoulderXCoeff;
      ny += chest * (bp.shoulderSlope * lateral - bp.shoulderLift);
    }
    if (hasRoll) {
      const float uwRoll = std::min(1.0f, 0.32f + 0.68f * uw);
      float s, c;
      FastSinCos(bp.bodyRollCoeff * uwRoll, s, c);
      const float dx = nx - bp.bodyPivotX;
      const float dy = ny - bp.bodyPivotY;
      nx = bp.bodyPivotX + dx * c - dy * s;
      ny = bp.bodyPivotY + dx * s + dy * c;
    }
    outX[i] = nx;
    outY[i] = ny;
  }
}

void ApplyHeadTransformFallbackBatch(
    const SimdHeadFallbackParams& hp,
    const float* inX,
    const float* inY,
    const float* rootW,
    float* outX,
    float* outY,
    size_t count) {
  if (count == 0) return;
  if (HasAvx2Fma()) {
    simd_avx2::ApplyHeadTransformFallbackBatch_AVX2(hp, inX, inY, rootW, outX, outY, count);
    return;
  }
  const bool useRw = hp.useRootWeight && rootW != nullptr;
  for (size_t i = 0; i < count; ++i) {
    const float rw = useRw ? rootW[i] : 0.0f;
    const float dx = useRw ? (hp.depthX + (kCrownDepthX - hp.depthX) * rw) : hp.depthX;
    const float dy = useRw ? (hp.depthY + (kCrownDepthY - hp.depthY) * rw) : hp.depthY;
    const float ps = useRw ? (hp.perspScale + (kCrownPerspective - hp.perspScale) * rw) : hp.perspScale;
    float rx = inX[i] - hp.headBase0X + hp.axPs * 14.5f * dx;
    float ry = inY[i] - hp.headBase0Y - hp.ayPs * 10.5f * dy;
    const float shrinkX = 1.0f - hp.absAxPs * ps;
    const float rxNorm = rx * (1.0f / 180.0f);
    ry += -(rxNorm * rxNorm) * hp.ayPs * 2.2f * dx;
    rx *= shrinkX;
    outX[i] = hp.liveHeadPivotX + rx * hp.cosHeadRoll - ry * hp.sinHeadRoll;
    outY[i] = hp.liveHeadPivotY + rx * hp.sinHeadRoll + ry * hp.cosHeadRoll;
  }
}

void ProjectSkullHairBatch(
    const SimdSkullHairParams& sp,
    const float* inX,
    const float* inY,
    const float* restY,
    float* outX,
    float* outY,
    size_t count) {
  if (count == 0) return;
  if (HasAvx2Fma()) {
    simd_avx2::ProjectSkullHairBatch_AVX2(sp, inX, inY, restY, outX, outY, count);
    return;
  }
  const auto& sk = sp.sk;
  const bool zeroTurn = (sk.yaw == 0.0f && sk.pitch == 0.0f);
  const bool doRelax = (restY != nullptr && sp.relaxFactor > 0.0f && std::fabs(sp.totalHeadRoll) >= 1e-5f);
  const float negRollRelax = -sp.totalHeadRoll * std::clamp(sp.relaxFactor, 0.0f, 1.0f);
  const float anchorDx = (sp.anchorDu * sk.c - sp.anchorDv * sk.s) * sk.size;
  const float anchorDy = (sp.anchorDu * sk.s + sp.anchorDv * sk.c) * sk.size;
  const float sg = sk.yaw < 0.0f ? -1.0f : 1.0f;
  const float upT = Clamp01(sk.pitch) * 0.55f;
  const HairKind primaryKind = sp.primaryDome ? HairKind::BANGS : HairKind::SIDE;

  for (size_t i = 0; i < count; ++i) {
    float sx = inX[i];
    float sy = inY[i];
    if (!zeroTurn) {
      if (sp.hasAnchor) {
        sx += anchorDx;
        sy += anchorDy;
      } else if (sp.primaryGrid) {
        const float dxp = sx - sk.cx;
        const float dyp = sy - sk.cy;
        const float u = dxp * sk.cInvSize + dyp * sk.sInvSize;
        const float v = -dxp * sk.sInvSize + dyp * sk.cInvSize;
        float hdu = 0.0f, hdv = 0.0f;
        SampleBlendedHairGrid(primaryKind, *sp.primaryGrid, u, v, hdu, hdv, false);
        if (sp.crownSealMode == 1 && sp.secondaryGrid) {
          float wdu = 0.0f, wdv = 0.0f;
          SampleBlendedHairGrid(HairKind::HEADWEAR, *sp.secondaryGrid, u, v, wdu, wdv, false);
          const float farT = SmoothScalar((u * sg - 0.25f) / 0.90f) * 0.45f;
          hdu += (wdu - hdu) * farT;
          hdv += (wdv - hdv) * upT;
        } else if (sp.crownSealMode == 2 && sp.secondaryGrid) {
          const float crownW = SmoothScalar((-1.15f - v) / 0.65f);
          if (crownW > 0.0f) {
            float sdu = 0.0f, sdv = 0.0f;
            SampleBlendedHairGrid(HairKind::SIDE, *sp.secondaryGrid, u, v, sdu, sdv, false);
            hdu += (sdu - hdu) * crownW;
            hdv += (sdv - hdv) * crownW;
          }
        }
        const float du = hdu - sk.neckU;
        const float dv = hdv - sk.neckV;
        sx += (du * sk.c - dv * sk.s) * sk.size;
        sy += (du * sk.s + dv * sk.c) * sk.size;
      }
    }
    const float dx = sx - sk.headBase0X;
    const float dy = sy - sk.headBase0Y;
    float ox = sk.liveHeadPivotX + dx * sk.cosHeadRoll - dy * sk.sinHeadRoll;
    float oy = sk.liveHeadPivotY + dx * sk.sinHeadRoll + dy * sk.cosHeadRoll;
    if (doRelax) {
      const float t = Clamp01((restY[i] - sp.relaxStartY) * sp.relaxInvRamp);
      if (t > 0.0f) {
        const float w = t * t * (3.0f - 2.0f * t);
        float rs, rc;
        FastSinCos(negRollRelax * w, rs, rc);
        const float rdx = ox - sk.liveHeadPivotX;
        const float rdy = oy - sk.liveHeadPivotY;
        ox = sk.liveHeadPivotX + rdx * rc - rdy * rs;
        oy = sk.liveHeadPivotY + rdx * rs + rdy * rc;
      }
    }
    outX[i] = ox;
    outY[i] = oy;
  }
}

void ProjectSkullFeatureBatch(
    const SimdSkullFeatureParams& sp,
    const float* inX,
    const float* inY,
    float* outX,
    float* outY,
    size_t count) {
  if (count == 0) return;
  if (HasAvx2Fma()) {
    simd_avx2::ProjectSkullFeatureBatch_AVX2(sp, inX, inY, outX, outY, count);
    return;
  }
  const auto& sk = sp.sk;
  const bool zeroTurn = (sk.yaw == 0.0f && sk.pitch == 0.0f);
  const float sinXScale = sp.sinX * (1.0f + sp.swayM1);
  const float cosXm1SubPinch = sp.cosXm1 - sp.duPinchCoeff;
  const float pivotPlusTurn = sp.pivotU + sp.turnDuAdd;
  const float eyeOpenBase = -0.016f * sp.up + 0.111f * sp.down;
  const float eyeFarCoeff = 0.064f * sp.up - 0.075f * sp.down;
  const float eyeNearCoeff = 0.032f * sp.down;
  const bool doCorr = sp.hasFaceCorr && sp.corrRows != nullptr && sp.corrRowCount >= 2;

  for (size_t i = 0; i < count; ++i) {
    float sx = inX[i];
    float sy = inY[i];
    if (!zeroTurn) {
      const float dxp = sx - sk.cx;
      const float dyp = sy - sk.cy;
      const float u = dxp * sk.cInvSize + dyp * sk.sInvSize;
      const float v = -dxp * sk.sInvSize + dyp * sk.cInvSize;
      const float cap = 1.0f - SmoothScalar((v + 1.0f) * (1.0f / 0.85f));
      const float side = std::min(1.24f, std::fabs(u));
      const float side2 = side * side;
      const float jaw = SmoothScalar((v - 0.18f) * (1.0f / 0.83f));
      const float shell = 0.32f - 0.12f * side2;
      float z = (0.83f + sp.zRoleBias) - 0.42f * side2 - 0.12f * jaw;
      z += (shell - z) * cap;
      const float h = v + 0.34f;
      const float dz = z * sp.cosY + h * sp.sinY * 0.24f;
      float du = u * cosXm1SubPinch + dz * sinXScale + pivotPlusTurn;
      const float vd = v * sp.invChin;
      const float lower = SmoothScalar((vd - 0.25f) * (1.0f / 0.73f));
      float foreshortenCoeff = sp.foreshortenNonEye;
      if (sp.isEye) {
        const float farEye = SmoothScalar((u * sp.turnSign + 0.2f) * 2.5f);
        foreshortenCoeff = eyeOpenBase + sp.turnAbs * (farEye * eyeFarCoeff + (1.0f - farEye) * eyeNearCoeff);
      }
      const float foreshorten = (v - sp.center) * foreshortenCoeff;
      const float arc = std::min(1.0f, side2);
      const float dv = sp.chin * ((sp.fall - 0.066f * arc) * sp.down - (sp.rise - 0.095f * arc) * sp.up) -
                       foreshorten + sp.tilt * u - 0.07f * sp.chinLiftCoeff * lower + sp.irisDvAdd;
      if (doCorr) {
        du += EvalFaceCorrScalar(sp.corrRows, sp.corrRowCount, sp.corrV0, sp.corrInvStep,
                                 sp.profileWidth, sp.invProfileWidth, u, v, true, false, false, 1.0f);
      }
      sx += (du * sk.c - dv * sk.s) * sk.size;
      sy += (du * sk.s + dv * sk.c) * sk.size;
    }
    const float dx = sx - sk.headBase0X;
    const float dy = sy - sk.headBase0Y;
    outX[i] = sk.liveHeadPivotX + dx * sk.cosHeadRoll - dy * sk.sinHeadRoll;
    outY[i] = sk.liveHeadPivotY + dx * sk.sinHeadRoll + dy * sk.cosHeadRoll;
  }
}

void ProjectSkullFaceBatch(
    const SimdSkullFaceParams& sp,
    const float* inX,
    const float* inY,
    float* outX,
    float* outY,
    size_t count) {
  if (count == 0) return;
  if (HasAvx2Fma()) {
    simd_avx2::ProjectSkullFaceBatch_AVX2(sp, inX, inY, outX, outY, count);
    return;
  }
  const auto& sk = sp.sk;
  const bool zeroTurn = (sk.yaw == 0.0f && sk.pitch == 0.0f);
  const bool doCorr = sp.hasFaceCorr && sp.corrRows != nullptr && sp.corrRowCount >= 2;
  const float lowerCrossScale = sp.sinY > 0.0f ? 1.0f : 0.6f;

  for (size_t i = 0; i < count; ++i) {
    float sx = inX[i];
    float sy = inY[i];
    if (!zeroTurn) {
      const float dxp = sx - sk.cx;
      const float dyp = sy - sk.cy;
      const float u = dxp * sk.cInvSize + dyp * sk.sInvSize;
      const float v = -dxp * sk.sInvSize + dyp * sk.cInvSize;
      const float cap = 1.0f - SmoothScalar((v + 1.0f) * (1.0f / 0.85f));
      const float side = std::min(1.24f, std::fabs(u));
      const float rim = SmoothScalar((side - 0.56f) * (1.0f / 0.53f));
      const float jaw = SmoothScalar((v - 0.18f) * (1.0f / 0.83f));
      const float shell = 0.32f - 0.12f * side * side;
      const float temple = 0.28f + 0.06f * jaw;
      const float cheek = temple + (1.0f - rim) * (0.43f - 0.28f * jaw);
      const float z = cheek + (shell - cheek) * cap;
      const float h = v + 0.34f;
      const float dz = z * sp.cosY + h * sp.sinY * 0.24f;
      const float flatten = 0.42f + 0.58f * sp.curvature * (1.0f - rim) * (1.0f - cap);
      float du = u * sp.cosXm1 * flatten + dz * sp.sinX + sp.pivotU;
      float dv = h * sp.cosYm1 * 0.65f - z * sp.sinY + sp.tilt * u * 0.74f;
      const float vd = v * sp.invChin;
      const float lower = SmoothScalar((vd - 0.25f) * (1.0f / 0.73f));
      const float cross = sp.tilt * u;
      const float cheekBand = SmoothScalar((vd + 0.26f) * (1.0f / 0.70f));
      const float contour = SmoothScalar((vd - 0.55f) * (1.0f / 0.45f));
      const float faceW = (1.0f - cap) *
                          (1.0f - SmoothScalar((side - 1.06f) * (1.0f / 0.34f))) *
                          (1.0f - SmoothScalar((vd - 0.96f) * (1.0f / 0.42f)));
      const float jawY = sp.chin * (sp.down * (0.17f - 0.115f * lower) - sp.up * (0.20f - 0.235f * lower)) * (1.0f - 0.8f * rim) +
                         cross * (1.0f - lowerCrossScale * lower) - 0.09f * sp.chinLiftCoeff * lower;
      dv += faceW * (jawY - dv);
      const float eyeBand = SmoothScalar((vd + 0.45f) * (1.0f / 0.45f)) * (1.0f - SmoothScalar((vd - 0.3f) * 2.5f));
      const float underJaw = SmoothScalar((vd - 0.2f) * (1.0f / 0.45f));
      du += faceW * (u * (0.085f * sp.up * eyeBand + 0.145f * sp.up * underJaw + 0.06f * sp.up * contour - 0.035f * sp.down * cheekBand) +
                     sk.yaw * (0.14f * contour - 0.038f * rim));
      const float far = SmoothScalar((u * sp.turnSign - 0.45f) * 2.0f);
      const float under = SmoothScalar((vd - 0.05f) * (1.0f / 0.3f)) * (1.0f - SmoothScalar((vd - 0.62f) * (1.0f / 0.3f)));
      du -= faceW * sk.yaw * far * (0.075f * under - 0.03f * (1.0f - SmoothScalar((vd + 0.1f) * (1.0f / 0.3f))));

      if (sp.isFaceBaseOrExtra && sp.bangsGrid) {
        const float underFh = SmoothScalar((-0.95f - v) * (1.0f / 0.65f));
        if (underFh > 0.0f) {
          float hdu = 0.0f, hdv = 0.0f;
          SampleBlendedHairGrid(HairKind::BANGS, *sp.bangsGrid, u, v, hdu, hdv, false);
          if (sp.crownSeal && sp.sideGrid) {
            const float crownW = SmoothScalar((-1.15f - v) * (1.0f / 0.65f));
            if (crownW > 0.0f) {
              float sdu = 0.0f, sdv = 0.0f;
              SampleBlendedHairGrid(HairKind::SIDE, *sp.sideGrid, u, v, sdu, sdv, false);
              hdu += (sdu - hdu) * crownW;
              hdv += (sdv - hdv) * crownW;
            }
          }
          du += (hdu - sk.neckU - du) * underFh;
          dv += (hdv - sk.neckV - dv) * underFh;
        }
      }
      if (doCorr) {
        du += EvalFaceCorrScalar(sp.corrRows, sp.corrRowCount, sp.corrV0, sp.corrInvStep,
                                 sp.profileWidth, sp.invProfileWidth, u, v,
                                 sp.isFaceBaseOrExtra, sp.crownSeal, sp.isFaceBaseOrExtra, sp.profileBot);
      }
      sx += (du * sk.c - dv * sk.s) * sk.size;
      sy += (du * sk.s + dv * sk.c) * sk.size;
    }
    const float dx = sx - sk.headBase0X;
    const float dy = sy - sk.headBase0Y;
    outX[i] = sk.liveHeadPivotX + dx * sk.cosHeadRoll - dy * sk.sinHeadRoll;
    outY[i] = sk.liveHeadPivotY + dx * sk.sinHeadRoll + dy * sk.cosHeadRoll;
  }
}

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
    float* ioY) {
  if (HasAvx2Fma()) {
    simd_avx2::ApplyRowCubicWarpBatch_AVX2(cols, rows, colBu0, colBu1, colBu2, colBu3, rowBv4, gridDx, gridDy, ioX, ioY);
    return;
  }
  const int stride = cols + 1;
  for (int r = 0; r <= rows; ++r) {
    const float bv0 = rowBv4[r * 4 + 0];
    const float bv1 = rowBv4[r * 4 + 1];
    const float bv2 = rowBv4[r * 4 + 2];
    const float bv3 = rowBv4[r * 4 + 3];
    const float sx0 = bv0 * gridDx[0] + bv1 * gridDx[4] + bv2 * gridDx[8] + bv3 * gridDx[12];
    const float sx1 = bv0 * gridDx[1] + bv1 * gridDx[5] + bv2 * gridDx[9] + bv3 * gridDx[13];
    const float sx2 = bv0 * gridDx[2] + bv1 * gridDx[6] + bv2 * gridDx[10] + bv3 * gridDx[14];
    const float sx3 = bv0 * gridDx[3] + bv1 * gridDx[7] + bv2 * gridDx[11] + bv3 * gridDx[15];
    const float sy0 = bv0 * gridDy[0] + bv1 * gridDy[4] + bv2 * gridDy[8] + bv3 * gridDy[12];
    const float sy1 = bv0 * gridDy[1] + bv1 * gridDy[5] + bv2 * gridDy[9] + bv3 * gridDy[13];
    const float sy2 = bv0 * gridDy[2] + bv1 * gridDy[6] + bv2 * gridDy[10] + bv3 * gridDy[14];
    const float sy3 = bv0 * gridDy[3] + bv1 * gridDy[7] + bv2 * gridDy[11] + bv3 * gridDy[15];
    float* rowX = ioX + static_cast<size_t>(r) * stride;
    float* rowY = ioY + static_cast<size_t>(r) * stride;
    for (int c = 0; c < stride; ++c) {
      rowX[c] += colBu0[c] * sx0 + colBu1[c] * sx1 + colBu2[c] * sx2 + colBu3[c] * sx3;
      rowY[c] += colBu0[c] * sy0 + colBu1[c] * sy1 + colBu2[c] * sy2 + colBu3[c] * sy3;
    }
  }
}

void ApplyBody6DofBatch(
    const SimdBody6DofParams& d,
    float* ioX,
    float* ioY,
    size_t count) {
  if (count == 0) return;
  if (HasAvx2Fma()) {
    simd_avx2::ApplyBody6DofBatch_AVX2(d, ioX, ioY, count);
    return;
  }
  const float dySpan = d.dyPosSpan + d.dyLeanSpan;
  for (size_t i = 0; i < count; ++i) {
    const float x = ioX[i];
    const float y = ioY[i];
    const float t = Clamp01((d.pivotY - y) * d.invSpan115);
    const float s = t * t * (3.0f - 2.0f * t);
    ioX[i] = d.pivotX + (x - d.pivotX) * (d.sxBase + d.sxSpan * s) + (d.dxBase + d.dxSpan * s);
    ioY[i] = d.focusY + (y - d.focusY) * (d.syBase + d.sySpan * s) + (d.dyPosBase + dySpan * s);
  }
}

void ApplyBustSoftBatch(
    const SimdBustParams& bp,
    const float* inX,
    const float* inY,
    float* outX,
    float* outY,
    size_t count) {
  if (count == 0) return;
  if (HasAvx2Fma()) {
    simd_avx2::ApplyBustSoftBatch_AVX2(bp, inX, inY, outX, outY, count);
    return;
  }
  const float sqX = -bp.radiusX * bp.squash * 0.5f;
  const float sqY = bp.radiusY * bp.squash;
  for (size_t i = 0; i < count; ++i) {
    const float x = inX[i], y = inY[i];
    float sdx = 0.0f, sdy = 0.0f, wsum = 0.0f;
    for (int side = 0; side < 2; ++side) {
      const float lx = (x - (side == 0 ? bp.lx : bp.rx)) * bp.invRx;
      const float ly = (y - (side == 0 ? bp.ly : bp.ry)) * bp.invRy;
      const float d2 = lx * lx + ly * ly;
      if (d2 >= 1.0f) continue;
      const float f = 1.0f - d2;
      const float w = f * f;
      const float t = Clamp01((ly + 1.0f) * 0.625f);
      const float hang = 0.35f + 0.65f * t * t * (3.0f - 2.0f * t);
      const float wh = w * hang;
      sdx += (bp.dx + lx * sqX) * wh;
      sdy += (bp.dy + ly * sqY) * wh;
      wsum += w;
    }
    if (wsum > 1.0f) {
      const float invW = 1.0f / wsum;
      sdx *= invW;
      sdy *= invW;
    }
    outX[i] = x + sdx;
    outY[i] = y + sdy;
  }
}

void DeformHairSidePass1Batch(
    const SimdHairSideParams& hp,
    const float* srcX,
    const float* srcY,
    const float* preW1,
    const float* preW2,
    const float* preStrandW,
    float* outX,
    float* outY,
    size_t count) {
  if (count == 0) return;
  if (HasAvx2Fma()) {
    simd_avx2::DeformHairSidePass1Batch_AVX2(hp, srcX, srcY, preW1, preW2, preStrandW, outX, outY, count);
    return;
  }
  if (hp.skullActive) {
    const bool doRot = std::fabs(hp.sideRotK) >= 1e-7f;
    for (size_t i = 0; i < count; ++i) {
      const float fr = preStrandW[i];
      const float x = srcX[i] + (hp.kSway1 * preW1[i] + hp.kSway2 * preW2[i]) * fr;
      const float y = srcY[i] + (hp.kLift * preW2[i]) * fr;
      if (doRot) {
        float rs = 0.0f, rc = 1.0f;
        FastSinCos(hp.sideRotK * fr, rs, rc);
        const float dx = x - hp.pivotX, dy = y - hp.pivotY;
        outX[i] = hp.pivotX + dx * rc - dy * rs;
        outY[i] = hp.pivotY + dx * rs + dy * rc;
      } else {
        outX[i] = x;
        outY[i] = y;
      }
    }
  } else {
    for (size_t i = 0; i < count; ++i) {
      const float x = srcX[i] + hp.kSway1 * preW1[i] + hp.kSway2 * preW2[i];
      const float y = srcY[i] + hp.kLift * preW2[i];
      const float dx = x - hp.pivotX, dy = y - hp.pivotY;
      outX[i] = hp.pivotX + dx * hp.partRotC - dy * hp.partRotS;
      outY[i] = hp.pivotY + dx * hp.partRotS + dy * hp.partRotC;
    }
  }
}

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
    size_t count) {
  if (count == 0) return;
  if (HasAvx2Fma()) {
    simd_avx2::DeformHairBackStrandPass1Batch_AVX2(hp, srcX, srcY, baseX, baseY, preW1, preW2, preStrandW, outX, outY, count);
    return;
  }
  const bool doFree = hp.freeMix > 0.0f;
  for (size_t i = 0; i < count; ++i) {
    const float bx = baseX[i];
    float x = srcX[i] + hp.hairBackSway1 * preW1[i] + (hp.hairBackSway2 + (bx - hp.headBase0X) * hp.spreadK) * preW2[i];
    float y = srcY[i] + hp.liftK * preW2[i];
    if (doFree) {
      const float by = baseY[i];
      const float fr = 1.0f - (1.0f - preStrandW[i]) * hp.freeMix;
      x = bx + (x - bx) * fr;
      y = by + (y - by) * fr;
    }
    outX[i] = x;
    outY[i] = y;
  }
}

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
    size_t count) {
  if (count == 0) return;
  if (HasAvx2Fma()) {
    simd_avx2::DeformHairBangsPass1Batch_AVX2(kx, ky, skullActive, srcX, srcY, preW2, preStrandW, outX, outY, count);
    return;
  }
  if (skullActive) {
    for (size_t i = 0; i < count; ++i) {
      outX[i] = srcX[i] + kx * preW2[i] * preStrandW[i];
      outY[i] = srcY[i] + ky * preW2[i];
    }
  } else {
    for (size_t i = 0; i < count; ++i) {
      outX[i] = srcX[i] + kx * preW2[i];
      outY[i] = srcY[i] + ky * preW2[i];
    }
  }
}

void ScatterDeformedPosBatch(
    const float* inX,
    const float* inY,
    float* dstInterleaved,
    float* stagingPosXY,
    size_t count) {
  if (count == 0) return;
  if (HasAvx2Fma()) {
    simd_avx2::ScatterDeformedPosBatch_AVX2(inX, inY, dstInterleaved, stagingPosXY, count);
    return;
  }
  for (size_t i = 0; i < count; ++i) {
    const float x = inX[i];
    const float y = inY[i];
    dstInterleaved[i * 2] = x;
    dstInterleaved[i * 2 + 1] = y;
    stagingPosXY[i * 2] = x;
    stagingPosXY[i * 2 + 1] = y;
  }
}

void TransformRigidBone2DBatch(
    const SkinBoneMatrix2D& mat,
    const float* baseX,
    const float* baseY,
    float* ioX,
    float* ioY,
    size_t count) {
  if (count == 0) return;
  if (HasAvx2Fma()) {
    simd_avx2::TransformRigidBone2DBatch_AVX2(mat, baseX, baseY, ioX, ioY, count);
    return;
  }
  if (baseX && baseY) {
    for (size_t i = 0; i < count; ++i) {
      const float bx = baseX[i];
      const float by = baseY[i];
      const float wx = mat.a * bx + mat.b * by + mat.tx;
      const float wy = mat.c * bx + mat.d * by + mat.ty;
      ioX[i] += (wx - bx);
      ioY[i] += (wy - by);
    }
  } else {
    for (size_t i = 0; i < count; ++i) {
      const float x = ioX[i];
      const float y = ioY[i];
      ioX[i] = mat.a * x + mat.b * y + mat.tx;
      ioY[i] = mat.c * x + mat.d * y + mat.ty;
    }
  }
}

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
    size_t count) {
  if (count == 0 || !boneMats || boneCount == 0) return;
  if (HasAvx2Fma()) {
    simd_avx2::SkinVerticesLbs4Batch_AVX2(
        boneMats, boneCount, bIdx0, bIdx1, bIdx2, bIdx3,
        lx0, ly0, w0, lx1, ly1, w1, lx2, ly2, w2, lx3, ly3, w3,
        baseX, baseY, ioX, ioY, count);
    return;
  }
  const bool additive = (baseX != nullptr && baseY != nullptr);
  for (size_t i = 0; i < count; ++i) {
    const auto& m0 = boneMats[bIdx0[i] < boneCount ? bIdx0[i] : 0];
    const auto& m1 = boneMats[bIdx1[i] < boneCount ? bIdx1[i] : 0];
    const auto& m2 = boneMats[bIdx2[i] < boneCount ? bIdx2[i] : 0];
    const auto& m3 = boneMats[bIdx3[i] < boneCount ? bIdx3[i] : 0];

    const float sx =
        w0[i] * (m0.a * lx0[i] + m0.b * ly0[i] + m0.tx) +
        w1[i] * (m1.a * lx1[i] + m1.b * ly1[i] + m1.tx) +
        w2[i] * (m2.a * lx2[i] + m2.b * ly2[i] + m2.tx) +
        w3[i] * (m3.a * lx3[i] + m3.b * ly3[i] + m3.tx);
    const float sy =
        w0[i] * (m0.c * lx0[i] + m0.d * ly0[i] + m0.ty) +
        w1[i] * (m1.c * lx1[i] + m1.d * ly1[i] + m1.ty) +
        w2[i] * (m2.c * lx2[i] + m2.d * ly2[i] + m2.ty) +
        w3[i] * (m3.c * lx3[i] + m3.d * ly3[i] + m3.ty);

    if (additive) {
      ioX[i] += (sx - baseX[i]);
      ioY[i] += (sy - baseY[i]);
    } else {
      ioX[i] = sx;
      ioY[i] = sy;
    }
  }
}

}  // namespace langrig
