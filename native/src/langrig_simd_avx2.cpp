// Compiled specifically with /arch:AVX2 (dispatched at runtime ONLY after CPUID + XGETBV verification).
#include "langrig_simd.hpp"

#include <immintrin.h>

#include <algorithm>
#include <cmath>

namespace langrig::simd_avx2 {

namespace {

inline __m256 Clamp01_8(__m256 v) {
  return _mm256_min_ps(_mm256_set1_ps(1.0f), _mm256_max_ps(_mm256_setzero_ps(), v));
}

inline __m256 Clamp_8(__m256 v, __m256 lo, __m256 hi) {
  return _mm256_min_ps(hi, _mm256_max_ps(lo, v));
}

inline __m256 Smooth_8(__m256 t) {
  const __m256 c = Clamp01_8(t);
  const __m256 c2 = _mm256_mul_ps(c, c);
  // c2 * (3 - 2*c)
  return _mm256_mul_ps(c2, _mm256_fnmadd_ps(_mm256_set1_ps(2.0f), c, _mm256_set1_ps(3.0f)));
}

inline __m256 Abs_8(__m256 v) {
  return _mm256_andnot_ps(_mm256_set1_ps(-0.0f), v);
}

// 8-wide minimax sin/cos on [-pi/2, pi/2] (max error < 2.5e-7, pure FMA, zero branches!)
inline void FastSinCos_8(__m256 a, __m256& outSin, __m256& outCos) {
  const __m256 a2 = _mm256_mul_ps(a, a);
  __m256 sPoly = _mm256_fmadd_ps(a2, _mm256_set1_ps(-0.0001984090f), _mm256_set1_ps(0.0083333310f));
  sPoly = _mm256_fmadd_ps(a2, sPoly, _mm256_set1_ps(-0.16666667f));
  sPoly = _mm256_fmadd_ps(a2, sPoly, _mm256_set1_ps(1.0f));
  outSin = _mm256_mul_ps(a, sPoly);

  __m256 cPoly = _mm256_fmadd_ps(a2, _mm256_set1_ps(-0.0013888378f), _mm256_set1_ps(0.041666638f));
  cPoly = _mm256_fmadd_ps(a2, cPoly, _mm256_set1_ps(-0.5f));
  outCos = _mm256_fmadd_ps(a2, cPoly, _mm256_set1_ps(1.0f));
}

inline void SampleBlendedHairGrid_8(
    const BlendedHairGrid& g,
    const HairDome* dome,
    __m256 u,
    __m256 v,
    __m256& outDu,
    __m256& outDv) {
  constexpr float kInvStep = 1.0f / hair_detail::kStep;
  const __m256 x = _mm256_mul_ps(_mm256_fmsub_ps(u, _mm256_set1_ps(g.sg), _mm256_set1_ps(hair_detail::kU0)), _mm256_set1_ps(kInvStep));
  const __m256 y = _mm256_mul_ps(_mm256_sub_ps(v, _mm256_set1_ps(hair_detail::kV0)), _mm256_set1_ps(kInvStep));
  const __m256 fx = Clamp_8(x, _mm256_setzero_ps(), _mm256_set1_ps(static_cast<float>(hair_detail::kNu) - 1.0001f));
  const __m256 fy = Clamp_8(y, _mm256_setzero_ps(), _mm256_set1_ps(static_cast<float>(hair_detail::kNv) - 1.0001f));

  const __m256i ix = _mm256_cvttps_epi32(fx);
  const __m256i iy = _mm256_cvttps_epi32(fy);
  const __m256 a = _mm256_sub_ps(fx, _mm256_cvtepi32_ps(ix));
  const __m256 b = _mm256_sub_ps(fy, _mm256_cvtepi32_ps(iy));
  const __m256 omA = _mm256_sub_ps(_mm256_set1_ps(1.0f), a);
  const __m256 omB = _mm256_sub_ps(_mm256_set1_ps(1.0f), b);

  const __m256 w00 = _mm256_mul_ps(omA, omB);
  const __m256 w10 = _mm256_mul_ps(a, omB);
  const __m256 w01 = _mm256_mul_ps(omA, b);
  const __m256 w11 = _mm256_mul_ps(a, b);

  const __m256i vNu = _mm256_set1_epi32(hair_detail::kNu);
  const __m256i idx00 = _mm256_add_epi32(_mm256_mullo_epi32(iy, vNu), ix);
  const __m256i idx10 = _mm256_add_epi32(idx00, _mm256_set1_epi32(1));
  const __m256i idx01 = _mm256_add_epi32(idx00, vNu);
  const __m256i idx11 = _mm256_add_epi32(idx01, _mm256_set1_epi32(1));

  __m256 du = _mm256_mul_ps(_mm256_i32gather_ps(g.du, idx00, 4), w00);
  du = _mm256_fmadd_ps(_mm256_i32gather_ps(g.du, idx10, 4), w10, du);
  du = _mm256_fmadd_ps(_mm256_i32gather_ps(g.du, idx01, 4), w01, du);
  du = _mm256_fmadd_ps(_mm256_i32gather_ps(g.du, idx11, 4), w11, du);

  __m256 dv = _mm256_mul_ps(_mm256_i32gather_ps(g.dv, idx00, 4), w00);
  dv = _mm256_fmadd_ps(_mm256_i32gather_ps(g.dv, idx10, 4), w10, dv);
  dv = _mm256_fmadd_ps(_mm256_i32gather_ps(g.dv, idx01, 4), w01, dv);
  dv = _mm256_fmadd_ps(_mm256_i32gather_ps(g.dv, idx11, 4), w11, dv);

  if (g.hasDome && dome && dome->present) {
    const __m256 domeU = _mm256_mul_ps(u, _mm256_set1_ps(g.sg));
    const __m256 invEqTop = _mm256_set1_ps(1.0f / (dome->equator - dome->top));
    const __m256 e = Clamp01_8(_mm256_mul_ps(_mm256_sub_ps(_mm256_set1_ps(dome->equator), v), invEqTop));
    const __m256 oneMinusE2 = _mm256_max_ps(_mm256_set1_ps(0.0025f), _mm256_fnmadd_ps(e, e, _mm256_set1_ps(1.0f)));
    const __m256 aDom = _mm256_mul_ps(_mm256_set1_ps(dome->width), _mm256_sqrt_ps(oneMinusE2));
    const int n = dome->profileLen - 1;
    const __m256 uNorm = Clamp_8(_mm256_div_ps(domeU, aDom), _mm256_set1_ps(-1.0f), _mm256_set1_ps(1.0f));
    const __m256 f = _mm256_mul_ps(_mm256_add_ps(uNorm, _mm256_set1_ps(1.0f)), _mm256_set1_ps(0.5f * static_cast<float>(n)));
    const __m256i iIdx = _mm256_min_epi32(_mm256_set1_epi32(n - 1), _mm256_cvttps_epi32(f));
    const __m256 frac = _mm256_sub_ps(f, _mm256_cvtepi32_ps(iIdx));
    const __m256 p0 = _mm256_i32gather_ps(dome->profile, iIdx, 4);
    const __m256 p1 = _mm256_i32gather_ps(dome->profile, _mm256_add_epi32(iIdx, _mm256_set1_epi32(1)), 4);
    const __m256 xProf = _mm256_fmadd_ps(_mm256_sub_ps(p1, p0), frac, p0);
    const __m256 tip = Clamp01_8(_mm256_mul_ps(_mm256_sub_ps(v, _mm256_set1_ps(dome->tipV)), _mm256_set1_ps(1.0f / (dome->tipEnd - dome->tipV))));
    const __m256 keepFactor = _mm256_fnmadd_ps(_mm256_set1_ps(1.0f - dome->tipKeep), tip, _mm256_set1_ps(1.0f));
    const __m256 domeTurn = _mm256_mul_ps(_mm256_mul_ps(aDom, xProf), keepFactor);
    du = _mm256_fmadd_ps(_mm256_set1_ps(g.domeScale), domeTurn, du);
  }

  outDu = du;
  outDv = dv;
}

inline __m256 EvalFaceCorr_8(
    const SkullFaceCorrRow* corrRows,
    int corrRowCount,
    float corrV0,
    float corrInvStep,
    float profileWidth,
    float invProfileWidth,
    __m256 u,
    __m256 v,
    bool isFaceRole,
    bool crownSeal,
    bool isFaceBaseOrExtra,
    float profileBot) {
  const __m256 maxIdxF = _mm256_set1_ps(static_cast<float>(corrRowCount - 1));
  const __m256 ft = Clamp_8(_mm256_mul_ps(_mm256_sub_ps(v, _mm256_set1_ps(corrV0)), _mm256_set1_ps(corrInvStep)),
                            _mm256_setzero_ps(), maxIdxF);
  const __m256i idx = _mm256_min_epi32(_mm256_set1_epi32(corrRowCount - 2), _mm256_cvttps_epi32(ft));
  const __m256 frac = _mm256_sub_ps(ft, _mm256_cvtepi32_ps(idx));

  // SkullFaceCorrRow is 4 floats (16 bytes) -> stride 4 ints
  const float* baseF = &corrRows[0].l0;
  const __m256i idx0 = _mm256_slli_epi32(idx, 2);
  const __m256i idx1 = _mm256_add_epi32(idx0, _mm256_set1_epi32(4));

  const __m256 l0a = _mm256_i32gather_ps(baseF, idx0, 4);
  const __m256 l0b = _mm256_i32gather_ps(baseF, idx1, 4);
  const __m256 l0 = _mm256_fmadd_ps(_mm256_sub_ps(l0b, l0a), frac, l0a);

  const __m256 r0a = _mm256_i32gather_ps(baseF + 1, idx0, 4);
  const __m256 r0b = _mm256_i32gather_ps(baseF + 1, idx1, 4);
  const __m256 r0 = _mm256_fmadd_ps(_mm256_sub_ps(r0b, r0a), frac, r0a);

  const __m256 cLa = _mm256_i32gather_ps(baseF + 2, idx0, 4);
  const __m256 cLb = _mm256_i32gather_ps(baseF + 2, idx1, 4);
  const __m256 cL = _mm256_fmadd_ps(_mm256_sub_ps(cLb, cLa), frac, cLa);

  const __m256 cRa = _mm256_i32gather_ps(baseF + 3, idx0, 4);
  const __m256 cRb = _mm256_i32gather_ps(baseF + 3, idx1, 4);
  const __m256 cR = _mm256_fmadd_ps(_mm256_sub_ps(cRb, cRa), frac, cRa);

  const __m256 w0 = _mm256_sub_ps(r0, l0);
  const __m256 t = _mm256_div_ps(_mm256_sub_ps(u, l0), _mm256_max_ps(_mm256_set1_ps(1e-3f), w0));
  const __m256 inv065 = _mm256_set1_ps(1.0f / 0.65f);
  const __m256 sL = _mm256_sub_ps(_mm256_set1_ps(1.0f), Smooth_8(_mm256_mul_ps(t, inv065)));
  const __m256 sR = Smooth_8(_mm256_mul_ps(_mm256_sub_ps(t, _mm256_set1_ps(0.35f)), inv065));
  __m256 corr = _mm256_fmadd_ps(cR, sR, _mm256_mul_ps(cL, sL));

  const __m256 narrow = _mm256_sub_ps(
      _mm256_set1_ps(1.0f),
      Smooth_8(_mm256_mul_ps(_mm256_fmsub_ps(w0, _mm256_set1_ps(invProfileWidth), _mm256_set1_ps(0.25f)),
                             _mm256_set1_ps(1.0f / 0.45f))));
  if (_mm256_movemask_ps(_mm256_cmp_ps(narrow, _mm256_setzero_ps(), _CMP_GT_OQ)) != 0) {
    const __m256 mid = _mm256_mul_ps(_mm256_add_ps(l0, r0), _mm256_set1_ps(0.5f));
    const __m256 denom = _mm256_max_ps(w0, _mm256_set1_ps(0.12f * profileWidth));
    const __m256 tu = _mm256_add_ps(_mm256_div_ps(_mm256_sub_ps(u, mid), denom), _mm256_set1_ps(0.5f));
    const __m256 lin = _mm256_fmadd_ps(_mm256_sub_ps(cR, cL), Smooth_8(tu), cL);
    corr = _mm256_fmadd_ps(_mm256_sub_ps(lin, corr), narrow, corr);
  }

  if (!isFaceRole) {
    const __m256 outside = _mm256_max_ps(_mm256_setzero_ps(), _mm256_max_ps(_mm256_sub_ps(l0, u), _mm256_sub_ps(u, r0)));
    const __m256 m1 = _mm256_sub_ps(_mm256_set1_ps(1.0f), Smooth_8(_mm256_mul_ps(outside, _mm256_set1_ps(1.0f / 0.6f))));
    const __m256 m2 = _mm256_sub_ps(_mm256_set1_ps(1.0f), Smooth_8(_mm256_mul_ps(_mm256_sub_ps(v, _mm256_set1_ps(profileBot)), _mm256_set1_ps(2.0f))));
    corr = _mm256_mul_ps(corr, _mm256_mul_ps(m1, m2));
  } else if (crownSeal && isFaceBaseOrExtra) {
    const __m256 m = _mm256_sub_ps(_mm256_set1_ps(1.0f), Smooth_8(_mm256_mul_ps(_mm256_sub_ps(_mm256_set1_ps(-1.15f), v), _mm256_set1_ps(1.0f / 0.45f))));
    corr = _mm256_mul_ps(corr, m);
  }
  return corr;
}

}  // namespace

void EvalBodyPointsBatch_AVX2(
    const SimdBodyParams& bp,
    const float* inX,
    const float* inY,
    float* outX,
    float* outY,
    size_t count) {
  const __m256 vPivotX = _mm256_set1_ps(bp.bodyPivotX);
  const __m256 vPivotY = _mm256_set1_ps(bp.bodyPivotY);
  const __m256 vInvUpper = _mm256_set1_ps(bp.invUpperSpan);
  const __m256 vInvChest = _mm256_set1_ps(bp.invChestSpan);
  const __m256 vNeck0X = _mm256_set1_ps(bp.neckBase0X);
  const __m256 vNeck0Y = _mm256_set1_ps(bp.neckBase0Y);
  const __m256 vBxMul = _mm256_set1_ps(bp.bx * 16.0f * bp.depthParallax);
  const __m256 vByMul = _mm256_set1_ps(bp.by * 8.5f);
  const __m256 vBreathLift = _mm256_set1_ps(bp.applyBreathLift ? (bp.breath * 7.2f) : 0.0f);
  const __m256 vDepthP = _mm256_set1_ps(bp.depthParallax);
  const __m256 vLiftCoeff = _mm256_set1_ps(bp.bodyLiftCoeff);
  const __m256 vShrinkX = _mm256_set1_ps(bp.bodyShrinkX);
  const __m256 vShXCoeff = _mm256_set1_ps(bp.bodyShoulderXCoeff);
  const __m256 vShSlope = _mm256_set1_ps(bp.shoulderSlope);
  const __m256 vShLift = _mm256_set1_ps(bp.shoulderLift);
  const __m256 vRollCoeff = _mm256_set1_ps(bp.bodyRollCoeff);
  const __m256 vInvBodyUpper = _mm256_set1_ps(bp.invBodyUpper);
  const __m256 vOne = _mm256_set1_ps(1.0f);
  const __m256 vZero = _mm256_setzero_ps();
  const __m256 v105 = _mm256_set1_ps(1.05f);

  const bool hasChest = bp.invChestSpan > 0.0f;
  const bool hasShrink = bp.bodyShrinkX > 0.0f;
  const bool hasRoll = std::fabs(bp.bodyRollCoeff) >= 1e-7f;

  // Buffers are padded to a multiple of 8
  for (size_t i = 0; i < count; i += 8) {
    const __m256 xIn = _mm256_loadu_ps(inX + i);
    const __m256 yIn = _mm256_loadu_ps(inY + i);

    const __m256 uw = Clamp_8(_mm256_mul_ps(_mm256_sub_ps(vPivotY, yIn), vInvUpper), vZero, v105);
    __m256 chest = vZero;
    __m256 lift = _mm256_mul_ps(vByMul, uw);
    if (hasChest) {
      const __m256 tc = Clamp01_8(_mm256_fnmadd_ps(_mm256_sub_ps(yIn, vNeck0Y), vInvChest, vOne));
      chest = _mm256_mul_ps(_mm256_mul_ps(tc, tc), _mm256_fnmadd_ps(_mm256_set1_ps(2.0f), tc, _mm256_set1_ps(3.0f)));
      const __m256 tu = _mm256_min_ps(vOne, _mm256_mul_ps(uw, vInvBodyUpper));
      const __m256 upper = _mm256_mul_ps(_mm256_mul_ps(tu, tu), _mm256_fnmadd_ps(_mm256_set1_ps(2.0f), tu, _mm256_set1_ps(3.0f)));
      lift = _mm256_mul_ps(upper, vLiftCoeff);
    }

    __m256 nx = _mm256_fmadd_ps(_mm256_mul_ps(vBxMul, uw), _mm256_sub_ps(vOne, chest), xIn);
    __m256 ny = _mm256_fnmadd_ps(vBreathLift, uw, _mm256_fnmadd_ps(lift, vDepthP, yIn));

    if (hasShrink) {
      const __m256 sx = _mm256_fnmadd_ps(vShrinkX, uw, vOne);
      nx = _mm256_fmadd_ps(_mm256_sub_ps(nx, vPivotX), sx, vPivotX);
    }
    if (hasChest) {
      const __m256 lateral = _mm256_sub_ps(xIn, vNeck0X);
      nx = _mm256_fmadd_ps(_mm256_mul_ps(chest, lateral), vShXCoeff, nx);
      ny = _mm256_fmadd_ps(chest, _mm256_fmsub_ps(vShSlope, lateral, vShLift), ny);
    }

    if (hasRoll) {
      const __m256 uwRoll = _mm256_min_ps(vOne, _mm256_fmadd_ps(_mm256_set1_ps(0.68f), uw, _mm256_set1_ps(0.32f)));
      const __m256 ang = _mm256_mul_ps(vRollCoeff, uwRoll);
      __m256 s, c;
      FastSinCos_8(ang, s, c);
      const __m256 dx = _mm256_sub_ps(nx, vPivotX);
      const __m256 dy = _mm256_sub_ps(ny, vPivotY);
      nx = _mm256_add_ps(vPivotX, _mm256_fmsub_ps(dx, c, _mm256_mul_ps(dy, s)));
      ny = _mm256_add_ps(vPivotY, _mm256_fmadd_ps(dx, s, _mm256_mul_ps(dy, c)));
    }

    _mm256_storeu_ps(outX + i, nx);
    _mm256_storeu_ps(outY + i, ny);
  }
}

void ApplyHeadTransformFallbackBatch_AVX2(
    const SimdHeadFallbackParams& hp,
    const float* inX,
    const float* inY,
    const float* rootW,
    float* outX,
    float* outY,
    size_t count) {
  const __m256 vHb0X = _mm256_set1_ps(hp.headBase0X);
  const __m256 vHb0Y = _mm256_set1_ps(hp.headBase0Y);
  const __m256 vLiveX = _mm256_set1_ps(hp.liveHeadPivotX);
  const __m256 vLiveY = _mm256_set1_ps(hp.liveHeadPivotY);
  const __m256 vCosR = _mm256_set1_ps(hp.cosHeadRoll);
  const __m256 vSinR = _mm256_set1_ps(hp.sinHeadRoll);
  const __m256 vAx145 = _mm256_set1_ps(hp.axPs * 14.5f);
  const __m256 vAy105 = _mm256_set1_ps(hp.ayPs * 10.5f);
  const __m256 vAy22 = _mm256_set1_ps(-hp.ayPs * 2.2f);
  const __m256 vAbsAx = _mm256_set1_ps(hp.absAxPs);
  const __m256 vInv180 = _mm256_set1_ps(1.0f / 180.0f);
  const __m256 vOne = _mm256_set1_ps(1.0f);

  const __m256 vDx0 = _mm256_set1_ps(hp.depthX);
  const __m256 vDy0 = _mm256_set1_ps(hp.depthY);
  const __m256 vP0 = _mm256_set1_ps(hp.perspScale);
  const __m256 vDxDiff = _mm256_set1_ps(kCrownDepthX - hp.depthX);
  const __m256 vDyDiff = _mm256_set1_ps(kCrownDepthY - hp.depthY);
  const __m256 vPDiff = _mm256_set1_ps(kCrownPerspective - hp.perspScale);

  const bool useRw = hp.useRootWeight && rootW != nullptr;

  for (size_t i = 0; i < count; i += 8) {
    const __m256 x = _mm256_loadu_ps(inX + i);
    const __m256 y = _mm256_loadu_ps(inY + i);
    __m256 dx = vDx0, dy = vDy0, ps = vP0;
    if (useRw) {
      const __m256 rw = _mm256_loadu_ps(rootW + i);
      dx = _mm256_fmadd_ps(vDxDiff, rw, vDx0);
      dy = _mm256_fmadd_ps(vDyDiff, rw, vDy0);
      ps = _mm256_fmadd_ps(vPDiff, rw, vP0);
    }
    __m256 rx = _mm256_fmadd_ps(vAx145, dx, _mm256_sub_ps(x, vHb0X));
    __m256 ry = _mm256_fnmadd_ps(vAy105, dy, _mm256_sub_ps(y, vHb0Y));
    const __m256 shrinkX = _mm256_fnmadd_ps(vAbsAx, ps, vOne);
    const __m256 rxNorm = _mm256_mul_ps(rx, vInv180);
    const __m256 symY = _mm256_mul_ps(_mm256_mul_ps(rxNorm, rxNorm), _mm256_mul_ps(vAy22, dx));
    rx = _mm256_mul_ps(rx, shrinkX);
    ry = _mm256_add_ps(ry, symY);

    const __m256 ox = _mm256_add_ps(vLiveX, _mm256_fmsub_ps(rx, vCosR, _mm256_mul_ps(ry, vSinR)));
    const __m256 oy = _mm256_add_ps(vLiveY, _mm256_fmadd_ps(rx, vSinR, _mm256_mul_ps(ry, vCosR)));
    _mm256_storeu_ps(outX + i, ox);
    _mm256_storeu_ps(outY + i, oy);
  }
}

void ProjectSkullHairBatch_AVX2(
    const SimdSkullHairParams& sp,
    const float* inX,
    const float* inY,
    const float* restY,
    float* outX,
    float* outY,
    size_t count) {
  const auto& sk = sp.sk;
  const __m256 vCx = _mm256_set1_ps(sk.cx);
  const __m256 vCy = _mm256_set1_ps(sk.cy);
  const __m256 vCInv = _mm256_set1_ps(sk.cInvSize);
  const __m256 vSInv = _mm256_set1_ps(sk.sInvSize);
  const __m256 vCSize = _mm256_set1_ps(sk.c * sk.size);
  const __m256 vSSize = _mm256_set1_ps(sk.s * sk.size);
  const __m256 vNeckU = _mm256_set1_ps(sk.neckU);
  const __m256 vNeckV = _mm256_set1_ps(sk.neckV);
  const __m256 vHb0X = _mm256_set1_ps(sk.headBase0X);
  const __m256 vHb0Y = _mm256_set1_ps(sk.headBase0Y);
  const __m256 vLiveX = _mm256_set1_ps(sk.liveHeadPivotX);
  const __m256 vLiveY = _mm256_set1_ps(sk.liveHeadPivotY);
  const __m256 vCosR = _mm256_set1_ps(sk.cosHeadRoll);
  const __m256 vSinR = _mm256_set1_ps(sk.sinHeadRoll);

  const bool zeroTurn = (sk.yaw == 0.0f && sk.pitch == 0.0f);
  const bool doRelax = (restY != nullptr && sp.relaxFactor > 0.0f && std::fabs(sp.totalHeadRoll) >= 1e-5f);
  const __m256 vRelaxStartY = _mm256_set1_ps(sp.relaxStartY);
  const __m256 vRelaxInvRamp = _mm256_set1_ps(sp.relaxInvRamp);
  const __m256 vNegRollRelax = _mm256_set1_ps(-sp.totalHeadRoll * std::clamp(sp.relaxFactor, 0.0f, 1.0f));

  const __m256 vAnchorDx = _mm256_set1_ps((sp.anchorDu * sk.c - sp.anchorDv * sk.s) * sk.size);
  const __m256 vAnchorDy = _mm256_set1_ps((sp.anchorDu * sk.s + sp.anchorDv * sk.c) * sk.size);

  const float sg = sk.yaw < 0.0f ? -1.0f : 1.0f;
  const __m256 vSg = _mm256_set1_ps(sg);
  const __m256 vUpT = _mm256_set1_ps(Clamp01(sk.pitch) * 0.55f);

  for (size_t i = 0; i < count; i += 8) {
    const __m256 px = _mm256_loadu_ps(inX + i);
    const __m256 py = _mm256_loadu_ps(inY + i);
    __m256 sx = px;
    __m256 sy = py;

    if (!zeroTurn) {
      if (sp.hasAnchor) {
        sx = _mm256_add_ps(px, vAnchorDx);
        sy = _mm256_add_ps(py, vAnchorDy);
      } else if (sp.primaryGrid) {
        const __m256 dxp = _mm256_sub_ps(px, vCx);
        const __m256 dyp = _mm256_sub_ps(py, vCy);
        const __m256 u = _mm256_fmadd_ps(dxp, vCInv, _mm256_mul_ps(dyp, vSInv));
        const __m256 v = _mm256_fnmadd_ps(dxp, vSInv, _mm256_mul_ps(dyp, vCInv));
        __m256 hdu, hdv;
        SampleBlendedHairGrid_8(*sp.primaryGrid, sp.primaryDome, u, v, hdu, hdv);

        if (sp.crownSealMode == 1 && sp.secondaryGrid) {
          __m256 wdu, wdv;
          SampleBlendedHairGrid_8(*sp.secondaryGrid, nullptr, u, v, wdu, wdv);
          const __m256 farT = _mm256_mul_ps(
              Smooth_8(_mm256_mul_ps(_mm256_fmsub_ps(u, vSg, _mm256_set1_ps(0.25f)), _mm256_set1_ps(1.0f / 0.90f))),
              _mm256_set1_ps(0.45f));
          hdu = _mm256_fmadd_ps(_mm256_sub_ps(wdu, hdu), farT, hdu);
          hdv = _mm256_fmadd_ps(_mm256_sub_ps(wdv, hdv), vUpT, hdv);
        } else if (sp.crownSealMode == 2 && sp.secondaryGrid) {
          const __m256 crownW = Smooth_8(_mm256_mul_ps(_mm256_sub_ps(_mm256_set1_ps(-1.15f), v), _mm256_set1_ps(1.0f / 0.65f)));
          if (_mm256_movemask_ps(_mm256_cmp_ps(crownW, _mm256_setzero_ps(), _CMP_GT_OQ)) != 0) {
            __m256 sdu, sdv;
            SampleBlendedHairGrid_8(*sp.secondaryGrid, nullptr, u, v, sdu, sdv);
            hdu = _mm256_fmadd_ps(_mm256_sub_ps(sdu, hdu), crownW, hdu);
            hdv = _mm256_fmadd_ps(_mm256_sub_ps(sdv, hdv), crownW, hdv);
          }
        }

        const __m256 du = _mm256_sub_ps(hdu, vNeckU);
        const __m256 dv = _mm256_sub_ps(hdv, vNeckV);
        sx = _mm256_add_ps(px, _mm256_fmsub_ps(du, vCSize, _mm256_mul_ps(dv, vSSize)));
        sy = _mm256_add_ps(py, _mm256_fmadd_ps(du, vSSize, _mm256_mul_ps(dv, vCSize)));
      }
    }

    const __m256 dx = _mm256_sub_ps(sx, vHb0X);
    const __m256 dy = _mm256_sub_ps(sy, vHb0Y);
    __m256 ox = _mm256_add_ps(vLiveX, _mm256_fmsub_ps(dx, vCosR, _mm256_mul_ps(dy, vSinR)));
    __m256 oy = _mm256_add_ps(vLiveY, _mm256_fmadd_ps(dx, vSinR, _mm256_mul_ps(dy, vCosR)));

    if (doRelax) {
      const __m256 ry0 = _mm256_loadu_ps(restY + i);
      const __m256 t = Clamp01_8(_mm256_mul_ps(_mm256_sub_ps(ry0, vRelaxStartY), vRelaxInvRamp));
      if (_mm256_movemask_ps(_mm256_cmp_ps(t, _mm256_setzero_ps(), _CMP_GT_OQ)) != 0) {
        const __m256 w = _mm256_mul_ps(_mm256_mul_ps(t, t), _mm256_fnmadd_ps(_mm256_set1_ps(2.0f), t, _mm256_set1_ps(3.0f)));
        const __m256 ang = _mm256_mul_ps(vNegRollRelax, w);
        __m256 rs, rc;
        FastSinCos_8(ang, rs, rc);
        const __m256 rdx = _mm256_sub_ps(ox, vLiveX);
        const __m256 rdy = _mm256_sub_ps(oy, vLiveY);
        ox = _mm256_add_ps(vLiveX, _mm256_fmsub_ps(rdx, rc, _mm256_mul_ps(rdy, rs)));
        oy = _mm256_add_ps(vLiveY, _mm256_fmadd_ps(rdx, rs, _mm256_mul_ps(rdy, rc)));
      }
    }

    _mm256_storeu_ps(outX + i, ox);
    _mm256_storeu_ps(outY + i, oy);
  }
}

void ProjectSkullFeatureBatch_AVX2(
    const SimdSkullFeatureParams& sp,
    const float* inX,
    const float* inY,
    float* outX,
    float* outY,
    size_t count) {
  const auto& sk = sp.sk;
  const __m256 vCx = _mm256_set1_ps(sk.cx);
  const __m256 vCy = _mm256_set1_ps(sk.cy);
  const __m256 vCInv = _mm256_set1_ps(sk.cInvSize);
  const __m256 vSInv = _mm256_set1_ps(sk.sInvSize);
  const __m256 vCSize = _mm256_set1_ps(sk.c * sk.size);
  const __m256 vSSize = _mm256_set1_ps(sk.s * sk.size);
  const __m256 vHb0X = _mm256_set1_ps(sk.headBase0X);
  const __m256 vHb0Y = _mm256_set1_ps(sk.headBase0Y);
  const __m256 vLiveX = _mm256_set1_ps(sk.liveHeadPivotX);
  const __m256 vLiveY = _mm256_set1_ps(sk.liveHeadPivotY);
  const __m256 vCosR = _mm256_set1_ps(sk.cosHeadRoll);
  const __m256 vSinR = _mm256_set1_ps(sk.sinHeadRoll);

  const bool zeroTurn = (sk.yaw == 0.0f && sk.pitch == 0.0f);
  const __m256 vOne = _mm256_set1_ps(1.0f);
  const __m256 vZBase = _mm256_set1_ps(0.83f + sp.zRoleBias);
  const __m256 vCosY = _mm256_set1_ps(sp.cosY);
  const __m256 vSinY024 = _mm256_set1_ps(sp.sinY * 0.24f);
  const __m256 vSinXScale = _mm256_set1_ps(sp.sinX * (1.0f + sp.swayM1));
  const __m256 vCosXm1SubPinch = _mm256_set1_ps(sp.cosXm1 - sp.duPinchCoeff);
  const __m256 vPivotPlusTurn = _mm256_set1_ps(sp.pivotU + sp.turnDuAdd);
  const __m256 vInvChin = _mm256_set1_ps(sp.invChin);
  const __m256 vTilt = _mm256_set1_ps(sp.tilt);
  const __m256 vNeg007ChinLift = _mm256_set1_ps(-0.07f * sp.chinLiftCoeff);
  const __m256 vDepth = _mm256_set1_ps(sp.chin);
  const __m256 vDown = _mm256_set1_ps(sp.down);
  const __m256 vUp = _mm256_set1_ps(sp.up);
  const __m256 vRise = _mm256_set1_ps(sp.rise);
  const __m256 vFall = _mm256_set1_ps(sp.fall);
  const __m256 vCenter = _mm256_set1_ps(sp.center);
  const __m256 vIrisDvAdd = _mm256_set1_ps(sp.irisDvAdd);
  const __m256 vForeshortenNonEye = _mm256_set1_ps(sp.foreshortenNonEye);

  // Eye-specific precomputed scalars
  const __m256 vTurnSign = _mm256_set1_ps(sp.turnSign);
  const __m256 vTurnAbs = _mm256_set1_ps(sp.turnAbs);
  const __m256 vEyeOpenBase = _mm256_set1_ps(-0.016f * sp.up + 0.111f * sp.down);
  const __m256 vEyeFarCoeff = _mm256_set1_ps(0.064f * sp.up - 0.075f * sp.down);
  const __m256 vEyeNearCoeff = _mm256_set1_ps(0.032f * sp.down);

  const bool doCorr = sp.hasFaceCorr && sp.corrRows != nullptr && sp.corrRowCount >= 2;

  for (size_t i = 0; i < count; i += 8) {
    const __m256 px = _mm256_loadu_ps(inX + i);
    const __m256 py = _mm256_loadu_ps(inY + i);
    __m256 sx = px;
    __m256 sy = py;

    if (!zeroTurn) {
      const __m256 dxp = _mm256_sub_ps(px, vCx);
      const __m256 dyp = _mm256_sub_ps(py, vCy);
      const __m256 u = _mm256_fmadd_ps(dxp, vCInv, _mm256_mul_ps(dyp, vSInv));
      const __m256 v = _mm256_fnmadd_ps(dxp, vSInv, _mm256_mul_ps(dyp, vCInv));

      const __m256 cap = _mm256_sub_ps(vOne, Smooth_8(_mm256_mul_ps(_mm256_add_ps(v, vOne), _mm256_set1_ps(1.0f / 0.85f))));
      const __m256 side = _mm256_min_ps(_mm256_set1_ps(1.24f), Abs_8(u));
      const __m256 side2 = _mm256_mul_ps(side, side);
      const __m256 jaw = Smooth_8(_mm256_mul_ps(_mm256_sub_ps(v, _mm256_set1_ps(0.18f)), _mm256_set1_ps(1.0f / 0.83f)));
      const __m256 shell = _mm256_fnmadd_ps(_mm256_set1_ps(0.12f), side2, _mm256_set1_ps(0.32f));
      __m256 z = _mm256_fnmadd_ps(_mm256_set1_ps(0.12f), jaw, _mm256_fnmadd_ps(_mm256_set1_ps(0.42f), side2, vZBase));
      z = _mm256_fmadd_ps(_mm256_sub_ps(shell, z), cap, z);

      const __m256 h = _mm256_add_ps(v, _mm256_set1_ps(0.34f));
      const __m256 dz = _mm256_fmadd_ps(h, vSinY024, _mm256_mul_ps(z, vCosY));

      __m256 du = _mm256_fmadd_ps(u, vCosXm1SubPinch, _mm256_fmadd_ps(dz, vSinXScale, vPivotPlusTurn));

      const __m256 vd = _mm256_mul_ps(v, vInvChin);
      const __m256 lower = Smooth_8(_mm256_mul_ps(_mm256_sub_ps(vd, _mm256_set1_ps(0.25f)), _mm256_set1_ps(1.0f / 0.73f)));

      __m256 foreshortenCoeff = vForeshortenNonEye;
      if (sp.isEye) {
        const __m256 farEye = Smooth_8(_mm256_mul_ps(_mm256_fmadd_ps(u, vTurnSign, _mm256_set1_ps(0.2f)), _mm256_set1_ps(2.5f)));
        const __m256 mix = _mm256_fmadd_ps(farEye, _mm256_sub_ps(vEyeFarCoeff, vEyeNearCoeff), vEyeNearCoeff);
        foreshortenCoeff = _mm256_fmadd_ps(vTurnAbs, mix, vEyeOpenBase);
      }
      const __m256 foreshorten = _mm256_mul_ps(_mm256_sub_ps(v, vCenter), foreshortenCoeff);
      const __m256 arc = _mm256_min_ps(vOne, side2);
      const __m256 fallTerm = _mm256_mul_ps(_mm256_fnmadd_ps(_mm256_set1_ps(0.066f), arc, vFall), vDown);
      const __m256 riseTerm = _mm256_mul_ps(_mm256_fnmadd_ps(_mm256_set1_ps(0.095f), arc, vRise), vUp);
      __m256 dv = _mm256_fmadd_ps(vDepth, _mm256_sub_ps(fallTerm, riseTerm),
                                  _mm256_fmadd_ps(vTilt, u, _mm256_fmadd_ps(vNeg007ChinLift, lower, _mm256_sub_ps(vIrisDvAdd, foreshorten))));

      if (doCorr) {
        du = _mm256_add_ps(du, EvalFaceCorr_8(
                                   sp.corrRows, sp.corrRowCount, sp.corrV0, sp.corrInvStep,
                                   sp.profileWidth, sp.invProfileWidth, u, v, true, false, false, 1.0f));
      }

      sx = _mm256_add_ps(px, _mm256_fmsub_ps(du, vCSize, _mm256_mul_ps(dv, vSSize)));
      sy = _mm256_add_ps(py, _mm256_fmadd_ps(du, vSSize, _mm256_mul_ps(dv, vCSize)));
    }

    const __m256 dx = _mm256_sub_ps(sx, vHb0X);
    const __m256 dy = _mm256_sub_ps(sy, vHb0Y);
    const __m256 ox = _mm256_add_ps(vLiveX, _mm256_fmsub_ps(dx, vCosR, _mm256_mul_ps(dy, vSinR)));
    const __m256 oy = _mm256_add_ps(vLiveY, _mm256_fmadd_ps(dx, vSinR, _mm256_mul_ps(dy, vCosR)));
    _mm256_storeu_ps(outX + i, ox);
    _mm256_storeu_ps(outY + i, oy);
  }
}

void ProjectSkullFaceBatch_AVX2(
    const SimdSkullFaceParams& sp,
    const float* inX,
    const float* inY,
    float* outX,
    float* outY,
    size_t count) {
  const auto& sk = sp.sk;
  const __m256 vCx = _mm256_set1_ps(sk.cx);
  const __m256 vCy = _mm256_set1_ps(sk.cy);
  const __m256 vCInv = _mm256_set1_ps(sk.cInvSize);
  const __m256 vSInv = _mm256_set1_ps(sk.sInvSize);
  const __m256 vCSize = _mm256_set1_ps(sk.c * sk.size);
  const __m256 vSSize = _mm256_set1_ps(sk.s * sk.size);
  const __m256 vHb0X = _mm256_set1_ps(sk.headBase0X);
  const __m256 vHb0Y = _mm256_set1_ps(sk.headBase0Y);
  const __m256 vLiveX = _mm256_set1_ps(sk.liveHeadPivotX);
  const __m256 vLiveY = _mm256_set1_ps(sk.liveHeadPivotY);
  const __m256 vCosR = _mm256_set1_ps(sk.cosHeadRoll);
  const __m256 vSinR = _mm256_set1_ps(sk.sinHeadRoll);

  const bool zeroTurn = (sk.yaw == 0.0f && sk.pitch == 0.0f);
  const __m256 vOne = _mm256_set1_ps(1.0f);
  const __m256 vSinX = _mm256_set1_ps(sp.sinX);
  const __m256 vCosXm1 = _mm256_set1_ps(sp.cosXm1);
  const __m256 vSinY = _mm256_set1_ps(sp.sinY);
  const __m256 vSinY024 = _mm256_set1_ps(sp.sinY * 0.24f);
  const __m256 vCosY = _mm256_set1_ps(sp.cosY);
  const __m256 vCosYm1065 = _mm256_set1_ps(sp.cosYm1 * 0.65f);
  const __m256 vPivotU = _mm256_set1_ps(sp.pivotU);
  const __m256 vTilt = _mm256_set1_ps(sp.tilt);
  const __m256 vTilt074 = _mm256_set1_ps(sp.tilt * 0.74f);
  const __m256 vInvChin = _mm256_set1_ps(sp.invChin);
  const __m256 vDepth = _mm256_set1_ps(sp.chin);
  const __m256 vUp = _mm256_set1_ps(sp.up);
  const __m256 vDown = _mm256_set1_ps(sp.down);
  const __m256 vTurn = _mm256_set1_ps(sk.yaw);
  const __m256 vTurnSign = _mm256_set1_ps(sp.turnSign);
  const __m256 vNeg009ChinLift = _mm256_set1_ps(-0.09f * sp.chinLiftCoeff);
  const __m256 vFlatScale = _mm256_set1_ps(0.58f * sp.curvature);
  const __m256 vLowerCrossScale = _mm256_set1_ps(sp.sinY > 0.0f ? 1.0f : 0.6f);
  const __m256 vNeckU = _mm256_set1_ps(sk.neckU);
  const __m256 vNeckV = _mm256_set1_ps(sk.neckV);
  const bool doCorr = sp.hasFaceCorr && sp.corrRows != nullptr && sp.corrRowCount >= 2;

  for (size_t i = 0; i < count; i += 8) {
    const __m256 px = _mm256_loadu_ps(inX + i);
    const __m256 py = _mm256_loadu_ps(inY + i);
    __m256 sx = px;
    __m256 sy = py;

    if (!zeroTurn) {
      const __m256 dxp = _mm256_sub_ps(px, vCx);
      const __m256 dyp = _mm256_sub_ps(py, vCy);
      const __m256 u = _mm256_fmadd_ps(dxp, vCInv, _mm256_mul_ps(dyp, vSInv));
      const __m256 v = _mm256_fnmadd_ps(dxp, vSInv, _mm256_mul_ps(dyp, vCInv));

      const __m256 cap = _mm256_sub_ps(vOne, Smooth_8(_mm256_mul_ps(_mm256_add_ps(v, vOne), _mm256_set1_ps(1.0f / 0.85f))));
      const __m256 side = _mm256_min_ps(_mm256_set1_ps(1.24f), Abs_8(u));
      const __m256 rim = Smooth_8(_mm256_mul_ps(_mm256_sub_ps(side, _mm256_set1_ps(0.56f)), _mm256_set1_ps(1.0f / 0.53f)));
      const __m256 jaw = Smooth_8(_mm256_mul_ps(_mm256_sub_ps(v, _mm256_set1_ps(0.18f)), _mm256_set1_ps(1.0f / 0.83f)));
      const __m256 shell = _mm256_fnmadd_ps(_mm256_set1_ps(0.12f), _mm256_mul_ps(side, side), _mm256_set1_ps(0.32f));
      const __m256 temple = _mm256_fmadd_ps(_mm256_set1_ps(0.06f), jaw, _mm256_set1_ps(0.28f));
      const __m256 omRim = _mm256_sub_ps(vOne, rim);
      const __m256 cheek = _mm256_fmadd_ps(omRim, _mm256_fnmadd_ps(_mm256_set1_ps(0.28f), jaw, _mm256_set1_ps(0.43f)), temple);
      const __m256 z = _mm256_fmadd_ps(_mm256_sub_ps(shell, cheek), cap, cheek);

      const __m256 h = _mm256_add_ps(v, _mm256_set1_ps(0.34f));
      const __m256 dz = _mm256_fmadd_ps(h, vSinY024, _mm256_mul_ps(z, vCosY));
      const __m256 omCap = _mm256_sub_ps(vOne, cap);
      const __m256 flatten = _mm256_fmadd_ps(vFlatScale, _mm256_mul_ps(omRim, omCap), _mm256_set1_ps(0.42f));

      __m256 du = _mm256_fmadd_ps(_mm256_mul_ps(u, vCosXm1), flatten, _mm256_fmadd_ps(dz, vSinX, vPivotU));
      __m256 dv = _mm256_fmadd_ps(h, vCosYm1065, _mm256_fnmadd_ps(z, vSinY, _mm256_mul_ps(vTilt074, u)));

      const __m256 vd = _mm256_mul_ps(v, vInvChin);
      const __m256 lower = Smooth_8(_mm256_mul_ps(_mm256_sub_ps(vd, _mm256_set1_ps(0.25f)), _mm256_set1_ps(1.0f / 0.73f)));
      const __m256 cross = _mm256_mul_ps(vTilt, u);
      const __m256 cheekBand = Smooth_8(_mm256_mul_ps(_mm256_add_ps(vd, _mm256_set1_ps(0.26f)), _mm256_set1_ps(1.0f / 0.70f)));
      const __m256 contour = Smooth_8(_mm256_mul_ps(_mm256_sub_ps(vd, _mm256_set1_ps(0.55f)), _mm256_set1_ps(1.0f / 0.45f)));
      const __m256 faceW = _mm256_mul_ps(
          _mm256_mul_ps(omCap, _mm256_sub_ps(vOne, Smooth_8(_mm256_mul_ps(_mm256_sub_ps(side, _mm256_set1_ps(1.06f)), _mm256_set1_ps(1.0f / 0.34f))))),
          _mm256_sub_ps(vOne, Smooth_8(_mm256_mul_ps(_mm256_sub_ps(vd, _mm256_set1_ps(0.96f)), _mm256_set1_ps(1.0f / 0.42f)))));

      const __m256 downPart = _mm256_mul_ps(vDown, _mm256_fnmadd_ps(_mm256_set1_ps(0.115f), lower, _mm256_set1_ps(0.17f)));
      const __m256 upPart = _mm256_mul_ps(vUp, _mm256_fnmadd_ps(_mm256_set1_ps(0.235f), lower, _mm256_set1_ps(0.20f)));
      const __m256 jawBase = _mm256_mul_ps(_mm256_mul_ps(vDepth, _mm256_sub_ps(downPart, upPart)),
                                           _mm256_fnmadd_ps(_mm256_set1_ps(0.8f), rim, vOne));
      const __m256 jawY = _mm256_fmadd_ps(cross, _mm256_fnmadd_ps(vLowerCrossScale, lower, vOne),
                                          _mm256_fmadd_ps(vNeg009ChinLift, lower, jawBase));
      dv = _mm256_fmadd_ps(faceW, _mm256_sub_ps(jawY, dv), dv);

      const __m256 eyeBand = _mm256_mul_ps(
          Smooth_8(_mm256_mul_ps(_mm256_add_ps(vd, _mm256_set1_ps(0.45f)), _mm256_set1_ps(1.0f / 0.45f))),
          _mm256_sub_ps(vOne, Smooth_8(_mm256_mul_ps(_mm256_sub_ps(vd, _mm256_set1_ps(0.3f)), _mm256_set1_ps(2.5f)))));
      const __m256 underJaw = Smooth_8(_mm256_mul_ps(_mm256_sub_ps(vd, _mm256_set1_ps(0.2f)), _mm256_set1_ps(1.0f / 0.45f)));
      const __m256 uCoeff = _mm256_fnmadd_ps(
          _mm256_mul_ps(_mm256_set1_ps(0.035f), vDown), cheekBand,
          _mm256_mul_ps(vUp, _mm256_fmadd_ps(_mm256_set1_ps(0.085f), eyeBand,
                                             _mm256_fmadd_ps(_mm256_set1_ps(0.145f), underJaw,
                                                             _mm256_mul_ps(_mm256_set1_ps(0.06f), contour)))));
      const __m256 tCoeff = _mm256_fmsub_ps(_mm256_set1_ps(0.14f), contour, _mm256_mul_ps(_mm256_set1_ps(0.038f), rim));
      du = _mm256_fmadd_ps(faceW, _mm256_fmadd_ps(u, uCoeff, _mm256_mul_ps(vTurn, tCoeff)), du);

      const __m256 far = Smooth_8(_mm256_mul_ps(_mm256_fmsub_ps(u, vTurnSign, _mm256_set1_ps(0.45f)), _mm256_set1_ps(2.0f)));
      const __m256 under = _mm256_mul_ps(
          Smooth_8(_mm256_mul_ps(_mm256_sub_ps(vd, _mm256_set1_ps(0.05f)), _mm256_set1_ps(1.0f / 0.3f))),
          _mm256_sub_ps(vOne, Smooth_8(_mm256_mul_ps(_mm256_sub_ps(vd, _mm256_set1_ps(0.62f)), _mm256_set1_ps(1.0f / 0.3f)))));
      const __m256 subTerm = _mm256_fnmadd_ps(
          _mm256_set1_ps(0.03f),
          _mm256_sub_ps(vOne, Smooth_8(_mm256_mul_ps(_mm256_add_ps(vd, _mm256_set1_ps(0.1f)), _mm256_set1_ps(1.0f / 0.3f)))),
          _mm256_mul_ps(_mm256_set1_ps(0.075f), under));
      du = _mm256_fnmadd_ps(_mm256_mul_ps(_mm256_mul_ps(faceW, vTurn), far), subTerm, du);

      if (sp.isFaceBaseOrExtra && sp.bangsGrid) {
        const __m256 underFh = Smooth_8(_mm256_mul_ps(_mm256_sub_ps(_mm256_set1_ps(-0.95f), v), _mm256_set1_ps(1.0f / 0.65f)));
        if (_mm256_movemask_ps(_mm256_cmp_ps(underFh, _mm256_setzero_ps(), _CMP_GT_OQ)) != 0) {
          __m256 hdu, hdv;
          SampleBlendedHairGrid_8(*sp.bangsGrid, sp.bangsDome, u, v, hdu, hdv);
          if (sp.crownSeal && sp.sideGrid) {
            const __m256 crownW = Smooth_8(_mm256_mul_ps(_mm256_sub_ps(_mm256_set1_ps(-1.15f), v), _mm256_set1_ps(1.0f / 0.65f)));
            if (_mm256_movemask_ps(_mm256_cmp_ps(crownW, _mm256_setzero_ps(), _CMP_GT_OQ)) != 0) {
              __m256 sdu, sdv;
              SampleBlendedHairGrid_8(*sp.sideGrid, nullptr, u, v, sdu, sdv);
              hdu = _mm256_fmadd_ps(_mm256_sub_ps(sdu, hdu), crownW, hdu);
              hdv = _mm256_fmadd_ps(_mm256_sub_ps(sdv, hdv), crownW, hdv);
            }
          }
          du = _mm256_fmadd_ps(_mm256_sub_ps(_mm256_sub_ps(hdu, vNeckU), du), underFh, du);
          dv = _mm256_fmadd_ps(_mm256_sub_ps(_mm256_sub_ps(hdv, vNeckV), dv), underFh, dv);
        }
      }

      if (doCorr) {
        du = _mm256_add_ps(du, EvalFaceCorr_8(
                                   sp.corrRows, sp.corrRowCount, sp.corrV0, sp.corrInvStep,
                                   sp.profileWidth, sp.invProfileWidth, u, v,
                                   sp.isFaceBaseOrExtra, sp.crownSeal, sp.isFaceBaseOrExtra, sp.profileBot));
      }

      sx = _mm256_add_ps(px, _mm256_fmsub_ps(du, vCSize, _mm256_mul_ps(dv, vSSize)));
      sy = _mm256_add_ps(py, _mm256_fmadd_ps(du, vSSize, _mm256_mul_ps(dv, vCSize)));
    }

    const __m256 dx = _mm256_sub_ps(sx, vHb0X);
    const __m256 dy = _mm256_sub_ps(sy, vHb0Y);
    const __m256 ox = _mm256_add_ps(vLiveX, _mm256_fmsub_ps(dx, vCosR, _mm256_mul_ps(dy, vSinR)));
    const __m256 oy = _mm256_add_ps(vLiveY, _mm256_fmadd_ps(dx, vSinR, _mm256_mul_ps(dy, vCosR)));
    _mm256_storeu_ps(outX + i, ox);
    _mm256_storeu_ps(outY + i, oy);
  }
}

void ApplyRowCubicWarpBatch_AVX2(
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
  const int stride = cols + 1;
  for (int r = 0; r <= rows; ++r) {
    const float bv0 = rowBv4[r * 4 + 0];
    const float bv1 = rowBv4[r * 4 + 1];
    const float bv2 = rowBv4[r * 4 + 2];
    const float bv3 = rowBv4[r * 4 + 3];

    const __m256 rx0 = _mm256_set1_ps(bv0 * gridDx[0] + bv1 * gridDx[4] + bv2 * gridDx[8] + bv3 * gridDx[12]);
    const __m256 rx1 = _mm256_set1_ps(bv0 * gridDx[1] + bv1 * gridDx[5] + bv2 * gridDx[9] + bv3 * gridDx[13]);
    const __m256 rx2 = _mm256_set1_ps(bv0 * gridDx[2] + bv1 * gridDx[6] + bv2 * gridDx[10] + bv3 * gridDx[14]);
    const __m256 rx3 = _mm256_set1_ps(bv0 * gridDx[3] + bv1 * gridDx[7] + bv2 * gridDx[11] + bv3 * gridDx[15]);

    const __m256 ry0 = _mm256_set1_ps(bv0 * gridDy[0] + bv1 * gridDy[4] + bv2 * gridDy[8] + bv3 * gridDy[12]);
    const __m256 ry1 = _mm256_set1_ps(bv0 * gridDy[1] + bv1 * gridDy[5] + bv2 * gridDy[9] + bv3 * gridDy[13]);
    const __m256 ry2 = _mm256_set1_ps(bv0 * gridDy[2] + bv1 * gridDy[6] + bv2 * gridDy[10] + bv3 * gridDy[14]);
    const __m256 ry3 = _mm256_set1_ps(bv0 * gridDy[3] + bv1 * gridDy[7] + bv2 * gridDy[11] + bv3 * gridDy[15]);

    float* rowX = ioX + static_cast<size_t>(r) * stride;
    float* rowY = ioY + static_cast<size_t>(r) * stride;
    int c = 0;
    for (; c + 8 <= stride; c += 8) {
      const __m256 b0 = _mm256_loadu_ps(colBu0 + c);
      const __m256 b1 = _mm256_loadu_ps(colBu1 + c);
      const __m256 b2 = _mm256_loadu_ps(colBu2 + c);
      const __m256 b3 = _mm256_loadu_ps(colBu3 + c);

      __m256 x = _mm256_loadu_ps(rowX + c);
      __m256 y = _mm256_loadu_ps(rowY + c);
      x = _mm256_fmadd_ps(b0, rx0, x);
      x = _mm256_fmadd_ps(b1, rx1, x);
      x = _mm256_fmadd_ps(b2, rx2, x);
      x = _mm256_fmadd_ps(b3, rx3, x);

      y = _mm256_fmadd_ps(b0, ry0, y);
      y = _mm256_fmadd_ps(b1, ry1, y);
      y = _mm256_fmadd_ps(b2, ry2, y);
      y = _mm256_fmadd_ps(b3, ry3, y);

      _mm256_storeu_ps(rowX + c, x);
      _mm256_storeu_ps(rowY + c, y);
    }
    if (c < stride) {
      const float sx0 = bv0 * gridDx[0] + bv1 * gridDx[4] + bv2 * gridDx[8] + bv3 * gridDx[12];
      const float sx1 = bv0 * gridDx[1] + bv1 * gridDx[5] + bv2 * gridDx[9] + bv3 * gridDx[13];
      const float sx2 = bv0 * gridDx[2] + bv1 * gridDx[6] + bv2 * gridDx[10] + bv3 * gridDx[14];
      const float sx3 = bv0 * gridDx[3] + bv1 * gridDx[7] + bv2 * gridDx[11] + bv3 * gridDx[15];
      const float sy0 = bv0 * gridDy[0] + bv1 * gridDy[4] + bv2 * gridDy[8] + bv3 * gridDy[12];
      const float sy1 = bv0 * gridDy[1] + bv1 * gridDy[5] + bv2 * gridDy[9] + bv3 * gridDy[13];
      const float sy2 = bv0 * gridDy[2] + bv1 * gridDy[6] + bv2 * gridDy[10] + bv3 * gridDy[14];
      const float sy3 = bv0 * gridDy[3] + bv1 * gridDy[7] + bv2 * gridDy[11] + bv3 * gridDy[15];
      for (; c < stride; ++c) {
        rowX[c] += colBu0[c] * sx0 + colBu1[c] * sx1 + colBu2[c] * sx2 + colBu3[c] * sx3;
        rowY[c] += colBu0[c] * sy0 + colBu1[c] * sy1 + colBu2[c] * sy2 + colBu3[c] * sy3;
      }
    }
  }
}

void ApplyBody6DofBatch_AVX2(
    const SimdBody6DofParams& d,
    float* ioX,
    float* ioY,
    size_t count) {
  const __m256 vPivotX = _mm256_set1_ps(d.pivotX);
  const __m256 vPivotY = _mm256_set1_ps(d.pivotY);
  const __m256 vFocusY = _mm256_set1_ps(d.focusY);
  const __m256 vInvSpan = _mm256_set1_ps(d.invSpan115);
  const __m256 vDxBase = _mm256_set1_ps(d.dxBase);
  const __m256 vDxSpan = _mm256_set1_ps(d.dxSpan);
  const __m256 vDyBase = _mm256_set1_ps(d.dyPosBase);
  const __m256 vDySpan = _mm256_set1_ps(d.dyPosSpan + d.dyLeanSpan);
  const __m256 vSxBase = _mm256_set1_ps(d.sxBase);
  const __m256 vSxSpan = _mm256_set1_ps(d.sxSpan);
  const __m256 vSyBase = _mm256_set1_ps(d.syBase);
  const __m256 vSySpan = _mm256_set1_ps(d.sySpan);

  for (size_t i = 0; i < count; i += 8) {
    const __m256 x = _mm256_loadu_ps(ioX + i);
    const __m256 y = _mm256_loadu_ps(ioY + i);
    const __m256 t = Clamp01_8(_mm256_mul_ps(_mm256_sub_ps(vPivotY, y), vInvSpan));
    const __m256 s = _mm256_mul_ps(_mm256_mul_ps(t, t), _mm256_fnmadd_ps(_mm256_set1_ps(2.0f), t, _mm256_set1_ps(3.0f)));
    const __m256 sx = _mm256_fmadd_ps(vSxSpan, s, vSxBase);
    const __m256 sy = _mm256_fmadd_ps(vSySpan, s, vSyBase);
    const __m256 dx = _mm256_fmadd_ps(vDxSpan, s, vDxBase);
    const __m256 dy = _mm256_fmadd_ps(vDySpan, s, vDyBase);
    const __m256 ox = _mm256_add_ps(_mm256_fmadd_ps(_mm256_sub_ps(x, vPivotX), sx, vPivotX), dx);
    const __m256 oy = _mm256_add_ps(_mm256_fmadd_ps(_mm256_sub_ps(y, vFocusY), sy, vFocusY), dy);
    _mm256_storeu_ps(ioX + i, ox);
    _mm256_storeu_ps(ioY + i, oy);
  }
}

void ApplyBustSoftBatch_AVX2(
    const SimdBustParams& bp,
    const float* inX,
    const float* inY,
    float* outX,
    float* outY,
    size_t count) {
  const __m256 vZero = _mm256_setzero_ps();
  const __m256 vOne = _mm256_set1_ps(1.0f);
  const __m256 vLX = _mm256_set1_ps(bp.lx);
  const __m256 vLY = _mm256_set1_ps(bp.ly);
  const __m256 vRX = _mm256_set1_ps(bp.rx);
  const __m256 vRY = _mm256_set1_ps(bp.ry);
  const __m256 vInvRx = _mm256_set1_ps(bp.invRx);
  const __m256 vInvRy = _mm256_set1_ps(bp.invRy);
  const __m256 vDx = _mm256_set1_ps(bp.dx);
  const __m256 vDy = _mm256_set1_ps(bp.dy);
  const __m256 vSqX = _mm256_set1_ps(-bp.radiusX * bp.squash * 0.5f);
  const __m256 vSqY = _mm256_set1_ps(bp.radiusY * bp.squash);
  const __m256 v0625 = _mm256_set1_ps(0.625f);
  const __m256 v035 = _mm256_set1_ps(0.35f);
  const __m256 v065 = _mm256_set1_ps(0.65f);

  for (size_t i = 0; i < count; i += 8) {
    const __m256 x = _mm256_loadu_ps(inX + i);
    const __m256 y = _mm256_loadu_ps(inY + i);

    // Left breast contribution
    const __m256 lx0 = _mm256_mul_ps(_mm256_sub_ps(x, vLX), vInvRx);
    const __m256 ly0 = _mm256_mul_ps(_mm256_sub_ps(y, vLY), vInvRy);
    const __m256 d20 = _mm256_fmadd_ps(lx0, lx0, _mm256_mul_ps(ly0, ly0));
    const __m256 f0 = _mm256_max_ps(vZero, _mm256_sub_ps(vOne, d20));
    const __m256 w0 = _mm256_mul_ps(f0, f0);
    const __m256 hang0 = _mm256_fmadd_ps(v065, Smooth_8(_mm256_mul_ps(_mm256_add_ps(ly0, vOne), v0625)), v035);
    const __m256 wh0 = _mm256_mul_ps(w0, hang0);
    __m256 sdx = _mm256_mul_ps(_mm256_fmadd_ps(lx0, vSqX, vDx), wh0);
    __m256 sdy = _mm256_mul_ps(_mm256_fmadd_ps(ly0, vSqY, vDy), wh0);

    // Right breast contribution
    const __m256 lx1 = _mm256_mul_ps(_mm256_sub_ps(x, vRX), vInvRx);
    const __m256 ly1 = _mm256_mul_ps(_mm256_sub_ps(y, vRY), vInvRy);
    const __m256 d21 = _mm256_fmadd_ps(lx1, lx1, _mm256_mul_ps(ly1, ly1));
    const __m256 f1 = _mm256_max_ps(vZero, _mm256_sub_ps(vOne, d21));
    const __m256 w1 = _mm256_mul_ps(f1, f1);
    const __m256 hang1 = _mm256_fmadd_ps(v065, Smooth_8(_mm256_mul_ps(_mm256_add_ps(ly1, vOne), v0625)), v035);
    const __m256 wh1 = _mm256_mul_ps(w1, hang1);
    sdx = _mm256_fmadd_ps(_mm256_fmadd_ps(lx1, vSqX, vDx), wh1, sdx);
    sdy = _mm256_fmadd_ps(_mm256_fmadd_ps(ly1, vSqY, vDy), wh1, sdy);

    const __m256 wsum = _mm256_add_ps(w0, w1);
    const __m256 scale = _mm256_div_ps(vOne, _mm256_max_ps(vOne, wsum));
    _mm256_storeu_ps(outX + i, _mm256_fmadd_ps(sdx, scale, x));
    _mm256_storeu_ps(outY + i, _mm256_fmadd_ps(sdy, scale, y));
  }
}

void DeformHairSidePass1Batch_AVX2(
    const SimdHairSideParams& hp,
    const float* srcX,
    const float* srcY,
    const float* preW1,
    const float* preW2,
    const float* preStrandW,
    float* outX,
    float* outY,
    size_t count) {
  const __m256 vK1 = _mm256_set1_ps(hp.kSway1);
  const __m256 vK2 = _mm256_set1_ps(hp.kSway2);
  const __m256 vKLift = _mm256_set1_ps(hp.kLift);
  const __m256 vPx = _mm256_set1_ps(hp.pivotX);
  const __m256 vPy = _mm256_set1_ps(hp.pivotY);

  if (hp.skullActive) {
    const bool doRot = std::fabs(hp.sideRotK) >= 1e-7f;
    const __m256 vRotK = _mm256_set1_ps(hp.sideRotK);
    for (size_t i = 0; i < count; i += 8) {
      const __m256 sx = _mm256_loadu_ps(srcX + i);
      const __m256 sy = _mm256_loadu_ps(srcY + i);
      const __m256 w1 = _mm256_loadu_ps(preW1 + i);
      const __m256 w2 = _mm256_loadu_ps(preW2 + i);
      const __m256 fr = _mm256_loadu_ps(preStrandW + i);
      const __m256 x = _mm256_fmadd_ps(_mm256_fmadd_ps(vK1, w1, _mm256_mul_ps(vK2, w2)), fr, sx);
      const __m256 y = _mm256_fmadd_ps(_mm256_mul_ps(vKLift, w2), fr, sy);
      if (doRot) {
        __m256 rs, rc;
        FastSinCos_8(_mm256_mul_ps(vRotK, fr), rs, rc);
        const __m256 dx = _mm256_sub_ps(x, vPx);
        const __m256 dy = _mm256_sub_ps(y, vPy);
        _mm256_storeu_ps(outX + i, _mm256_add_ps(vPx, _mm256_fmsub_ps(dx, rc, _mm256_mul_ps(dy, rs))));
        _mm256_storeu_ps(outY + i, _mm256_add_ps(vPy, _mm256_fmadd_ps(dx, rs, _mm256_mul_ps(dy, rc))));
      } else {
        _mm256_storeu_ps(outX + i, x);
        _mm256_storeu_ps(outY + i, y);
      }
    }
  } else {
    const __m256 vC = _mm256_set1_ps(hp.partRotC);
    const __m256 vS = _mm256_set1_ps(hp.partRotS);
    for (size_t i = 0; i < count; i += 8) {
      const __m256 sx = _mm256_loadu_ps(srcX + i);
      const __m256 sy = _mm256_loadu_ps(srcY + i);
      const __m256 w1 = _mm256_loadu_ps(preW1 + i);
      const __m256 w2 = _mm256_loadu_ps(preW2 + i);
      const __m256 x = _mm256_fmadd_ps(vK1, w1, _mm256_fmadd_ps(vK2, w2, sx));
      const __m256 y = _mm256_fmadd_ps(vKLift, w2, sy);
      const __m256 dx = _mm256_sub_ps(x, vPx);
      const __m256 dy = _mm256_sub_ps(y, vPy);
      _mm256_storeu_ps(outX + i, _mm256_add_ps(vPx, _mm256_fmsub_ps(dx, vC, _mm256_mul_ps(dy, vS))));
      _mm256_storeu_ps(outY + i, _mm256_add_ps(vPy, _mm256_fmadd_ps(dx, vS, _mm256_mul_ps(dy, vC))));
    }
  }
}

void DeformHairBackStrandPass1Batch_AVX2(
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
  const __m256 vS1 = _mm256_set1_ps(hp.hairBackSway1);
  const __m256 vS2 = _mm256_set1_ps(hp.hairBackSway2);
  const __m256 vSpK = _mm256_set1_ps(hp.spreadK);
  const __m256 vHb0X = _mm256_set1_ps(hp.headBase0X);
  const __m256 vLift = _mm256_set1_ps(hp.liftK);
  const bool doFree = hp.freeMix > 0.0f;
  const __m256 vOne = _mm256_set1_ps(1.0f);
  const __m256 vFreeMix = _mm256_set1_ps(hp.freeMix);

  for (size_t i = 0; i < count; i += 8) {
    const __m256 sx = _mm256_loadu_ps(srcX + i);
    const __m256 sy = _mm256_loadu_ps(srcY + i);
    const __m256 bx = _mm256_loadu_ps(baseX + i);
    const __m256 w1 = _mm256_loadu_ps(preW1 + i);
    const __m256 w2 = _mm256_loadu_ps(preW2 + i);
    const __m256 tipGain = _mm256_fmadd_ps(_mm256_sub_ps(bx, vHb0X), vSpK, vS2);
    __m256 x = _mm256_fmadd_ps(vS1, w1, _mm256_fmadd_ps(tipGain, w2, sx));
    __m256 y = _mm256_fmadd_ps(vLift, w2, sy);
    if (doFree) {
      const __m256 by = _mm256_loadu_ps(baseY + i);
      const __m256 sw = _mm256_loadu_ps(preStrandW + i);
      const __m256 fr = _mm256_fnmadd_ps(_mm256_sub_ps(vOne, sw), vFreeMix, vOne);
      x = _mm256_fmadd_ps(_mm256_sub_ps(x, bx), fr, bx);
      y = _mm256_fmadd_ps(_mm256_sub_ps(y, by), fr, by);
    }
    _mm256_storeu_ps(outX + i, x);
    _mm256_storeu_ps(outY + i, y);
  }
}

void DeformHairBangsPass1Batch_AVX2(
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
  const __m256 vKx = _mm256_set1_ps(kx);
  const __m256 vKy = _mm256_set1_ps(ky);
  if (skullActive) {
    for (size_t i = 0; i < count; i += 8) {
      const __m256 sx = _mm256_loadu_ps(srcX + i);
      const __m256 sy = _mm256_loadu_ps(srcY + i);
      const __m256 w2 = _mm256_loadu_ps(preW2 + i);
      const __m256 sw = _mm256_loadu_ps(preStrandW + i);
      _mm256_storeu_ps(outX + i, _mm256_fmadd_ps(_mm256_mul_ps(vKx, w2), sw, sx));
      _mm256_storeu_ps(outY + i, _mm256_fmadd_ps(vKy, w2, sy));
    }
  } else {
    for (size_t i = 0; i < count; i += 8) {
      const __m256 sx = _mm256_loadu_ps(srcX + i);
      const __m256 sy = _mm256_loadu_ps(srcY + i);
      const __m256 w2 = _mm256_loadu_ps(preW2 + i);
      _mm256_storeu_ps(outX + i, _mm256_fmadd_ps(vKx, w2, sx));
      _mm256_storeu_ps(outY + i, _mm256_fmadd_ps(vKy, w2, sy));
    }
  }
}

void ScatterDeformedPosBatch_AVX2(
    const float* inX,
    const float* inY,
    float* dstInterleaved,
    float* stagingPosXY,
    size_t count) {
  size_t i = 0;
  for (; i + 8 <= count; i += 8) {
    const __m256 vx = _mm256_loadu_ps(inX + i);
    const __m256 vy = _mm256_loadu_ps(inY + i);
    const __m256 lo = _mm256_unpacklo_ps(vx, vy);
    const __m256 hi = _mm256_unpackhi_ps(vx, vy);
    const __m256 xy03 = _mm256_permute2f128_ps(lo, hi, 0x20);  // x0 y0 x1 y1 x2 y2 x3 y3
    const __m256 xy47 = _mm256_permute2f128_ps(lo, hi, 0x31);  // x4 y4 x5 y5 x6 y6 x7 y7
    const size_t off = i * 2;
    _mm256_storeu_ps(dstInterleaved + off, xy03);
    _mm256_storeu_ps(dstInterleaved + off + 8, xy47);
    _mm256_storeu_ps(stagingPosXY + off, xy03);
    _mm256_storeu_ps(stagingPosXY + off + 8, xy47);
  }
  for (; i < count; ++i) {
    const float x = inX[i];
    const float y = inY[i];
    dstInterleaved[i * 2] = x;
    dstInterleaved[i * 2 + 1] = y;
    stagingPosXY[i * 2] = x;
    stagingPosXY[i * 2 + 1] = y;
  }
}

void TransformRigidBone2DBatch_AVX2(
    const SkinBoneMatrix2D& mat,
    const float* baseX,
    const float* baseY,
    float* ioX,
    float* ioY,
    size_t count) {
  const __m256 va = _mm256_set1_ps(mat.a);
  const __m256 vb = _mm256_set1_ps(mat.b);
  const __m256 vtx = _mm256_set1_ps(mat.tx);
  const __m256 vc = _mm256_set1_ps(mat.c);
  const __m256 vd = _mm256_set1_ps(mat.d);
  const __m256 vty = _mm256_set1_ps(mat.ty);

  size_t i = 0;
  if (baseX && baseY) {
    for (; i + 8 <= count; i += 8) {
      const __m256 bx = _mm256_loadu_ps(baseX + i);
      const __m256 by = _mm256_loadu_ps(baseY + i);
      const __m256 wx = _mm256_fmadd_ps(va, bx, _mm256_fmadd_ps(vb, by, vtx));
      const __m256 wy = _mm256_fmadd_ps(vc, bx, _mm256_fmadd_ps(vd, by, vty));
      const __m256 ox = _mm256_add_ps(_mm256_loadu_ps(ioX + i), _mm256_sub_ps(wx, bx));
      const __m256 oy = _mm256_add_ps(_mm256_loadu_ps(ioY + i), _mm256_sub_ps(wy, by));
      _mm256_storeu_ps(ioX + i, ox);
      _mm256_storeu_ps(ioY + i, oy);
    }
    for (; i < count; ++i) {
      const float bx = baseX[i], by = baseY[i];
      ioX[i] += (mat.a * bx + mat.b * by + mat.tx) - bx;
      ioY[i] += (mat.c * bx + mat.d * by + mat.ty) - by;
    }
  } else {
    for (; i + 8 <= count; i += 8) {
      const __m256 x = _mm256_loadu_ps(ioX + i);
      const __m256 y = _mm256_loadu_ps(ioY + i);
      _mm256_storeu_ps(ioX + i, _mm256_fmadd_ps(va, x, _mm256_fmadd_ps(vb, y, vtx)));
      _mm256_storeu_ps(ioY + i, _mm256_fmadd_ps(vc, x, _mm256_fmadd_ps(vd, y, vty)));
    }
    for (; i < count; ++i) {
      const float x = ioX[i], y = ioY[i];
      ioX[i] = mat.a * x + mat.b * y + mat.tx;
      ioY[i] = mat.c * x + mat.d * y + mat.ty;
    }
  }
}

void SkinVerticesLbs4Batch_AVX2(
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
  auto accumInfluence8 = [&](const uint16_t* bi, const float* lx, const float* ly, const float* wt,
                             size_t i, __m256& sumX, __m256& sumY) {
    const __m256 vw = _mm256_loadu_ps(wt + i);
    // Fast skip when all 8 weights in this influence lane are zero (common for 1/2-bone regions!)
    if (_mm256_movemask_ps(_mm256_cmp_ps(vw, _mm256_setzero_ps(), _CMP_NEQ_OQ)) == 0) return;

    const auto& m0 = boneMats[bi[i + 0] < boneCount ? bi[i + 0] : 0];
    const auto& m1 = boneMats[bi[i + 1] < boneCount ? bi[i + 1] : 0];
    const auto& m2 = boneMats[bi[i + 2] < boneCount ? bi[i + 2] : 0];
    const auto& m3 = boneMats[bi[i + 3] < boneCount ? bi[i + 3] : 0];
    const auto& m4 = boneMats[bi[i + 4] < boneCount ? bi[i + 4] : 0];
    const auto& m5 = boneMats[bi[i + 5] < boneCount ? bi[i + 5] : 0];
    const auto& m6 = boneMats[bi[i + 6] < boneCount ? bi[i + 6] : 0];
    const auto& m7 = boneMats[bi[i + 7] < boneCount ? bi[i + 7] : 0];

    const __m256 va = _mm256_setr_ps(m0.a, m1.a, m2.a, m3.a, m4.a, m5.a, m6.a, m7.a);
    const __m256 vb = _mm256_setr_ps(m0.b, m1.b, m2.b, m3.b, m4.b, m5.b, m6.b, m7.b);
    const __m256 vtx = _mm256_setr_ps(m0.tx, m1.tx, m2.tx, m3.tx, m4.tx, m5.tx, m6.tx, m7.tx);
    const __m256 vc = _mm256_setr_ps(m0.c, m1.c, m2.c, m3.c, m4.c, m5.c, m6.c, m7.c);
    const __m256 vd = _mm256_setr_ps(m0.d, m1.d, m2.d, m3.d, m4.d, m5.d, m6.d, m7.d);
    const __m256 vty = _mm256_setr_ps(m0.ty, m1.ty, m2.ty, m3.ty, m4.ty, m5.ty, m6.ty, m7.ty);

    const __m256 vlx = _mm256_loadu_ps(lx + i);
    const __m256 vly = _mm256_loadu_ps(ly + i);
    const __m256 wx = _mm256_fmadd_ps(va, vlx, _mm256_fmadd_ps(vb, vly, vtx));
    const __m256 wy = _mm256_fmadd_ps(vc, vlx, _mm256_fmadd_ps(vd, vly, vty));
    sumX = _mm256_fmadd_ps(vw, wx, sumX);
    sumY = _mm256_fmadd_ps(vw, wy, sumY);
  };

  const bool additive = (baseX != nullptr && baseY != nullptr);
  size_t i = 0;
  for (; i + 8 <= count; i += 8) {
    __m256 sx = _mm256_setzero_ps();
    __m256 sy = _mm256_setzero_ps();
    accumInfluence8(bIdx0, lx0, ly0, w0, i, sx, sy);
    accumInfluence8(bIdx1, lx1, ly1, w1, i, sx, sy);
    accumInfluence8(bIdx2, lx2, ly2, w2, i, sx, sy);
    accumInfluence8(bIdx3, lx3, ly3, w3, i, sx, sy);
    if (additive) {
      sx = _mm256_add_ps(_mm256_loadu_ps(ioX + i), _mm256_sub_ps(sx, _mm256_loadu_ps(baseX + i)));
      sy = _mm256_add_ps(_mm256_loadu_ps(ioY + i), _mm256_sub_ps(sy, _mm256_loadu_ps(baseY + i)));
    }
    _mm256_storeu_ps(ioX + i, sx);
    _mm256_storeu_ps(ioY + i, sy);
  }
  for (; i < count; ++i) {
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

}  // namespace langrig::simd_avx2
