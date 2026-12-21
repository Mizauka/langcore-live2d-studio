#include "langrig_skeleton.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace langrig {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;

inline float ClampF(float v, float lo, float hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

inline float WrapAngleDeg(float deg) {
  deg = std::fmod(deg, 360.0f);
  if (deg > 180.0f) deg -= 360.0f;
  if (deg < -180.0f) deg += 360.0f;
  return deg;
}

// Cubic Bezier time inversion matching Spine / CSS curves: (0,0)-(cx1,cy1)-(cx2,cy2)-(1,1)
float EvalCubicBezierCurve(float u, float cx1, float cy1, float cx2, float cy2) {
  u = ClampF(u, 0.0f, 1.0f);
  float t = u;
  for (int iter = 0; iter < 6; ++iter) {
    const float mt = 1.0f - t;
    const float x = 3.0f * mt * mt * t * cx1 + 3.0f * mt * t * t * cx2 + t * t * t;
    const float dx = 3.0f * mt * mt * cx1 + 6.0f * mt * t * (cx2 - cx1) + 3.0f * t * t * (1.0f - cx2);
    const float err = x - u;
    if (std::fabs(err) < 1e-5f || std::fabs(dx) < 1e-6f) break;
    t = ClampF(t - err / dx, 0.0f, 1.0f);
  }
  const float mt = 1.0f - t;
  return 3.0f * mt * mt * t * cy1 + 3.0f * mt * t * t * cy2 + t * t * t;
}

// Point-to-segment distance squared in 2D
float PointSegmentDistSq(float px, float py, float ax, float ay, float bx, float by) {
  const float abx = bx - ax;
  const float aby = by - ay;
  const float len2 = abx * abx + aby * aby;
  if (len2 <= 1e-6f) {
    const float dx = px - ax;
    const float dy = py - ay;
    return dx * dx + dy * dy;
  }
  const float t = ClampF(((px - ax) * abx + (py - ay) * aby) / len2, 0.0f, 1.0f);
  const float cx = ax + abx * t;
  const float cy = ay + aby * t;
  const float dx = px - cx;
  const float dy = py - cy;
  return dx * dx + dy * dy;
}

}  // namespace

SkinBoneMatrix2D SkinBoneMatrix2D::Inverted() const {
  const float det = a * d - b * c;
  if (std::fabs(det) < 1e-7f) {
    return SkinBoneMatrix2D{};
  }
  const float invDet = 1.0f / det;
  SkinBoneMatrix2D inv;
  inv.a = d * invDet;
  inv.b = -b * invDet;
  inv.c = -c * invDet;
  inv.d = a * invDet;
  inv.tx = -(inv.a * tx + inv.b * ty);
  inv.ty = -(inv.c * tx + inv.d * ty);
  return inv;
}

SkinBoneMatrix2D SkinBoneMatrix2D::Multiply(const SkinBoneMatrix2D& lhs, const SkinBoneMatrix2D& rhs) {
  SkinBoneMatrix2D out;
  out.a = lhs.a * rhs.a + lhs.b * rhs.c;
  out.b = lhs.a * rhs.b + lhs.b * rhs.d;
  out.tx = lhs.a * rhs.tx + lhs.b * rhs.ty + lhs.tx;
  out.c = lhs.c * rhs.a + lhs.d * rhs.c;
  out.d = lhs.c * rhs.b + lhs.d * rhs.d;
  out.ty = lhs.c * rhs.tx + lhs.d * rhs.ty + lhs.ty;
  return out;
}

void SkeletonRuntime::Configure(const RigSkeletonSpec& spec) {
  Reset();
  bones_.clear();
  boneIndexById_.clear();
  boneChildren_.clear();
  ikConstraints_.clear();
  transformConstraints_.clear();
  slots_.clear();
  slotIndexById_.clear();
  skins_.clear();
  skinIndexById_.clear();
  clips_.clear();
  clipIndexById_.clear();
  localPoses_.clear();
  setupWorldMats_.clear();
  invSetupWorldMats_.clear();
  worldMats_.clear();
  prevWorldMats_.clear();
  deltaMats_.clear();

  hasSkeleton_ = spec.present && !spec.bones.empty();
  if (!hasSkeleton_) return;

  // 1. Topological sort of bones (parents always before children, safe against cycles/missing parents)
  std::unordered_map<std::string, size_t> rawIdx;
  for (size_t i = 0; i < spec.bones.size(); ++i) {
    rawIdx[spec.bones[i].id] = i;
  }
  std::vector<uint8_t> visited(spec.bones.size(), 0);  // 0=unvisited, 1=visiting, 2=done
  std::vector<size_t> order;
  order.reserve(spec.bones.size());

  auto dfs = [&](auto&& self, size_t i) -> void {
    if (visited[i] == 2) return;
    if (visited[i] == 1) return;  // break cycle safely
    visited[i] = 1;
    const auto& pId = spec.bones[i].parent;
    if (!pId.empty()) {
      auto it = rawIdx.find(pId);
      if (it != rawIdx.end() && it->second != i) {
        self(self, it->second);
      }
    }
    visited[i] = 2;
    order.push_back(i);
  };
  for (size_t i = 0; i < spec.bones.size(); ++i) {
    dfs(dfs, i);
  }

  bones_.reserve(order.size());
  for (size_t rawI : order) {
    BoneDef bd = spec.bones[rawI];
    const int newIdx = static_cast<int>(bones_.size());
    boneIndexById_[bd.id] = newIdx;
    bones_.push_back(std::move(bd));
  }

  boneChildren_.resize(bones_.size());
  for (size_t i = 0; i < bones_.size(); ++i) {
    if (!bones_[i].parent.empty()) {
      auto it = boneIndexById_.find(bones_[i].parent);
      if (it != boneIndexById_.end() && it->second < static_cast<int>(i)) {
        bones_[i].parentIndex = it->second;
        boneChildren_[static_cast<size_t>(it->second)].push_back(static_cast<int>(i));
      } else {
        bones_[i].parentIndex = -1;
      }
    } else {
      bones_[i].parentIndex = -1;
    }
  }

  // 2. Resolve IK & Transform constraints
  for (auto ik : spec.ikConstraints) {
    ik.boneIndices.clear();
    for (const auto& bid : ik.bones) {
      int bi = FindBoneIndex(bid);
      if (bi >= 0) ik.boneIndices.push_back(bi);
    }
    ik.targetIndex = FindBoneIndex(ik.target);
    if (!ik.boneIndices.empty() && ik.targetIndex >= 0) {
      ikConstraints_.push_back(std::move(ik));
    }
  }
  std::stable_sort(ikConstraints_.begin(), ikConstraints_.end(),
                   [](const auto& a, const auto& b) { return a.order < b.order; });

  for (auto tc : spec.transformConstraints) {
    tc.boneIndices.clear();
    for (const auto& bid : tc.bones) {
      int bi = FindBoneIndex(bid);
      if (bi >= 0) tc.boneIndices.push_back(bi);
    }
    tc.targetIndex = FindBoneIndex(tc.target);
    if (!tc.boneIndices.empty() && tc.targetIndex >= 0) {
      transformConstraints_.push_back(std::move(tc));
    }
  }
  std::stable_sort(transformConstraints_.begin(), transformConstraints_.end(),
                   [](const auto& a, const auto& b) { return a.order < b.order; });

  // 3. Resolve Slots, Skins & Clips
  for (auto sl : spec.slots) {
    sl.boneIndex = FindBoneIndex(sl.bone);
    slotIndexById_[sl.id] = static_cast<int>(slots_.size());
    slots_.push_back(std::move(sl));
  }
  for (auto sk : spec.skins) {
    skinIndexById_[sk.id] = static_cast<int>(skins_.size());
    skins_.push_back(std::move(sk));
  }
  activeSkinId_ = spec.defaultSkin;
  if (activeSkinId_.empty() && !skins_.empty()) {
    activeSkinId_ = skins_[0].id;
  }

  for (auto cl : spec.clips) {
    for (auto& bt : cl.boneTracks) {
      bt.boneIndex = FindBoneIndex(bt.boneId);
    }
    clipIndexById_[cl.id] = static_cast<int>(clips_.size());
    clips_.push_back(std::move(cl));
  }

  // 4. Precompute bind/setup world matrices & inverse setup matrices
  const size_t n = bones_.size();
  localPoses_.resize(n);
  setupWorldMats_.resize(n);
  invSetupWorldMats_.resize(n);
  worldMats_.resize(n);
  prevWorldMats_.resize(n);
  deltaMats_.resize(n);

  for (size_t i = 0; i < n; ++i) {
    localPoses_[i] = {
        bones_[i].x, bones_[i].y, bones_[i].rotation,
        bones_[i].scaleX, bones_[i].scaleY, bones_[i].shearX, bones_[i].shearY};
  }
  for (size_t i = 0; i < n; ++i) {
    UpdateBoneWorld(static_cast<int>(i));
  }
  setupWorldMats_ = worldMats_;
  for (size_t i = 0; i < n; ++i) {
    invSetupWorldMats_[i] = setupWorldMats_[i].Inverted();
    deltaMats_[i] = SkinBoneMatrix2D{};
    prevWorldMats_[i] = worldMats_[i];
  }

  // Initialize default slots
  activeSlots_.clear();
  for (const auto& sl : slots_) {
    activeSlots_[sl.id] = sl.defaultAttachment;
  }
  if (!activeSkinId_.empty()) {
    auto it = skinIndexById_.find(activeSkinId_);
    if (it != skinIndexById_.end()) {
      for (const auto& [slotId, att] : skins_[static_cast<size_t>(it->second)].slotAttachments) {
        activeSlots_[slotId] = att;
      }
    }
  }
  prevActiveSlots_ = activeSlots_;
  stateDirty_ = true;
  poseVersion_ = 1;
}

void SkeletonRuntime::Reset() {
  boneOverrides_.clear();
  ikOverrides_.clear();
  slotOverrides_.clear();
  activeClipIndex_ = -1;
  clipPlaying_ = false;
  clipTime_ = 0.0f;
  clipSpeed_ = 1.0f;
  clipWeight_ = 1.0f;
  stateDirty_ = true;
}

int SkeletonRuntime::FindBoneIndex(const std::string& id) const {
  auto it = boneIndexById_.find(id);
  return it != boneIndexById_.end() ? it->second : -1;
}

void SkeletonRuntime::UpdateBoneWorld(int idx) {
  const BoneDef& def = bones_[static_cast<size_t>(idx)];
  const BoneLocalPose& lp = localPoses_[static_cast<size_t>(idx)];
  SkinBoneMatrix2D& w = worldMats_[static_cast<size_t>(idx)];

  const float rotRad = lp.rotation * kDegToRad;
  const float sxRad = (lp.rotation + lp.shearX) * kDegToRad;
  const float syRad = (lp.rotation + 90.0f + lp.shearY) * kDegToRad;
  const float la = std::cos(sxRad) * lp.scaleX;
  const float lb = std::cos(syRad) * lp.scaleY;
  const float lc = std::sin(sxRad) * lp.scaleX;
  const float ld = std::sin(syRad) * lp.scaleY;

  if (def.parentIndex < 0) {
    w.a = la;
    w.b = lb;
    w.c = lc;
    w.d = ld;
    w.tx = lp.x;
    w.ty = lp.y;
    return;
  }

  const SkinBoneMatrix2D& pw = worldMats_[static_cast<size_t>(def.parentIndex)];
  w.tx = pw.a * lp.x + pw.b * lp.y + pw.tx;
  w.ty = pw.c * lp.x + pw.d * lp.y + pw.ty;

  switch (def.inherit) {
    case BoneInheritMode::Normal: {
      w.a = pw.a * la + pw.b * lc;
      w.b = pw.a * lb + pw.b * ld;
      w.c = pw.c * la + pw.d * lc;
      w.d = pw.c * lb + pw.d * ld;
      break;
    }
    case BoneInheritMode::OnlyTranslation: {
      w.a = la;
      w.b = lb;
      w.c = lc;
      w.d = ld;
      break;
    }
    case BoneInheritMode::NoRotationOrReflection: {
      const float s = pw.a * pw.a + pw.c * pw.c;
      float prx = 0.0f;
      if (s > 1e-5f) {
        const float det = pw.a * pw.d - pw.b * pw.c;
        const float sgn = det < 0.0f ? -1.0f : 1.0f;
        const float px = std::sqrt(s);
        const float py = std::sqrt(std::max(0.0f, pw.b * pw.b + pw.d * pw.d)) * sgn;
        w.a = px * la;
        w.b = px * lb;
        w.c = py * lc;
        w.d = py * ld;
        (void)prx;
      } else {
        w.a = la; w.b = lb; w.c = lc; w.d = ld;
      }
      break;
    }
    case BoneInheritMode::NoScale:
    case BoneInheritMode::NoScaleOrReflection: {
      const float pa = pw.a, pb = pw.b, pc = pw.c, pd = pw.d;
      const float lenX = std::hypot(pa, pc);
      const float nx = lenX > 1e-5f ? (pa / lenX) : 1.0f;
      const float ny = lenX > 1e-5f ? (pc / lenX) : 0.0f;
      const float det = pa * pd - pb * pc;
      const float flip = (def.inherit == BoneInheritMode::NoScale && det < 0.0f) ? -1.0f : 1.0f;
      const float bx = -ny * flip;
      const float by = nx * flip;
      w.a = nx * la + bx * lc;
      w.b = nx * lb + bx * ld;
      w.c = ny * la + by * lc;
      w.d = ny * lb + by * ld;
      break;
    }
  }
  (void)rotRad;
}

void SkeletonRuntime::UpdateSubtreeWorld(int rootIdx) {
  UpdateBoneWorld(rootIdx);
  for (int child : boneChildren_[static_cast<size_t>(rootIdx)]) {
    UpdateSubtreeWorld(child);
  }
}

void SkeletonRuntime::SolveIkConstraint(const IkConstraintDef& ik, float mixOverride, int bendOverride) {
  const float mix = ClampF(mixOverride, 0.0f, 1.0f);
  if (mix <= 1e-5f || ik.targetIndex < 0 || ik.boneIndices.empty()) return;

  const SkinBoneMatrix2D& targetW = worldMats_[static_cast<size_t>(ik.targetIndex)];
  const float targetX = targetW.tx;
  const float targetY = targetW.ty;

  if (ik.boneIndices.size() == 1) {
    // Analytic 1-Bone IK (aim bone +X axis at target)
    const int bIdx = ik.boneIndices[0];
    const SkinBoneMatrix2D& bw = worldMats_[static_cast<size_t>(bIdx)];
    const float dx = targetX - bw.tx;
    const float dy = targetY - bw.ty;
    if (dx * dx + dy * dy < 1e-6f) return;

    const float curAngle = std::atan2(bw.c, bw.a) * kRadToDeg;
    const float desiredAngle = std::atan2(dy, dx) * kRadToDeg;
    const float delta = WrapAngleDeg(desiredAngle - curAngle) * mix;
    localPoses_[static_cast<size_t>(bIdx)].rotation += delta;

    if ((ik.compress || ik.stretch) && bones_[static_cast<size_t>(bIdx)].length > 1e-4f) {
      const float curLen = bones_[static_cast<size_t>(bIdx)].length * std::hypot(bw.a, bw.c);
      const float dist = std::hypot(dx, dy);
      if (curLen > 1e-4f) {
        const float ratio = dist / curLen;
        if ((ik.compress && ratio < 1.0f) || (ik.stretch && ratio > 1.0f)) {
          const float s = 1.0f + (ratio - 1.0f) * mix;
          localPoses_[static_cast<size_t>(bIdx)].scaleX *= s;
          if (ik.uniform) localPoses_[static_cast<size_t>(bIdx)].scaleY *= s;
        }
      }
    }
    UpdateSubtreeWorld(bIdx);
    return;
  }

  // Analytic 2-Bone Law-of-Cosines IK (Spine standard)
  const int pIdx = ik.boneIndices[0];
  const int cIdx = ik.boneIndices[1];
  const SkinBoneMatrix2D& pw = worldMats_[static_cast<size_t>(pIdx)];
  const SkinBoneMatrix2D& cw = worldMats_[static_cast<size_t>(cIdx)];

  // Compute parent-space coordinates by transforming target & child through parent's parent
  SkinBoneMatrix2D invGrandParent{};
  if (bones_[static_cast<size_t>(pIdx)].parentIndex >= 0) {
    invGrandParent = worldMats_[static_cast<size_t>(bones_[static_cast<size_t>(pIdx)].parentIndex)].Inverted();
  }

  float px = 0.0f, py = 0.0f;
  float cx = 0.0f, cy = 0.0f;
  float tx = 0.0f, ty = 0.0f;
  invGrandParent.TransformPoint(pw.tx, pw.ty, px, py);
  invGrandParent.TransformPoint(cw.tx, cw.ty, cx, cy);
  invGrandParent.TransformPoint(targetX, targetY, tx, ty);

  // Child tip in world -> grandparent space
  float tipWx = 0.0f, tipWy = 0.0f;
  const float childLenLocal = std::max(1.0f, bones_[static_cast<size_t>(cIdx)].length);
  cw.TransformPoint(childLenLocal, 0.0f, tipWx, tipWy);
  float ex = 0.0f, ey = 0.0f;
  invGrandParent.TransformPoint(tipWx, tipWy, ex, ey);

  const float l1 = std::hypot(cx - px, cy - py);
  const float l2 = std::hypot(ex - cx, ey - cy);
  if (l1 < 1e-4f || l2 < 1e-4f) return;

  const float dx = tx - px;
  const float dy = ty - py;
  float d = std::hypot(dx, dy);
  if (d < 1e-5f) return;

  // Optional softness eases target distance smoothly before full extension
  const float maxReach = l1 + l2;
  if (ik.softness > 1e-4f && d > maxReach - ik.softness) {
    const float soft = ik.softness;
    const float da = maxReach - soft;
    const float excess = d - da;
    d = da + soft * (1.0f - std::exp(-excess / soft));
  }

  const float minReach = std::fabs(l1 - l2) + 1e-4f;
  const float clampedD = ClampF(d, minReach, maxReach - 1e-4f);

  const float cosA = ClampF((l1 * l1 + clampedD * clampedD - l2 * l2) / (2.0f * l1 * clampedD), -1.0f, 1.0f);
  const float cosB = ClampF((l1 * l1 + l2 * l2 - clampedD * clampedD) / (2.0f * l1 * l2), -1.0f, 1.0f);

  const float bendSign = bendOverride >= 0 ? 1.0f : -1.0f;
  const float baseAngle = std::atan2(dy, dx);
  const float a1Target = (baseAngle - bendSign * std::acos(cosA)) * kRadToDeg;
  const float a2LocalTarget = (bendSign * (kPi - std::acos(cosB))) * kRadToDeg;

  // Current angles in grandparent space
  const float a1Cur = std::atan2(cy - py, cx - px) * kRadToDeg;
  const float a2CurWorld = std::atan2(ey - cy, ex - cx) * kRadToDeg;
  const float a2LocalCur = WrapAngleDeg(a2CurWorld - a1Cur);

  const float delta1 = WrapAngleDeg(a1Target - a1Cur) * mix;
  const float delta2 = WrapAngleDeg(a2LocalTarget - a2LocalCur) * mix;

  localPoses_[static_cast<size_t>(pIdx)].rotation += delta1;
  localPoses_[static_cast<size_t>(cIdx)].rotation += delta2;

  if (ik.stretch && d > maxReach) {
    const float ratio = 1.0f + ((d / maxReach) - 1.0f) * mix;
    localPoses_[static_cast<size_t>(pIdx)].scaleX *= ratio;
    if (ik.uniform) localPoses_[static_cast<size_t>(pIdx)].scaleY *= ratio;
  }

  UpdateSubtreeWorld(pIdx);
}

void SkeletonRuntime::SolveTransformConstraint(const TransformConstraintDef& tc) {
  if (tc.targetIndex < 0 || tc.boneIndices.empty()) return;
  const SkinBoneMatrix2D& tw = worldMats_[static_cast<size_t>(tc.targetIndex)];
  const BoneLocalPose& tlp = localPoses_[static_cast<size_t>(tc.targetIndex)];

  for (int bIdx : tc.boneIndices) {
    BoneLocalPose& lp = localPoses_[static_cast<size_t>(bIdx)];
    if (tc.local) {
      if (tc.rotateMix > 0.0f) {
        const float targetR = (tc.relative ? lp.rotation : 0.0f) + tlp.rotation + tc.offsetRotation;
        lp.rotation += WrapAngleDeg(targetR - lp.rotation) * tc.rotateMix;
      }
      if (tc.translateMix > 0.0f) {
        const float tx = (tc.relative ? lp.x : 0.0f) + tlp.x + tc.offsetX;
        const float ty = (tc.relative ? lp.y : 0.0f) + tlp.y + tc.offsetY;
        lp.x += (tx - lp.x) * tc.translateMix;
        lp.y += (ty - lp.y) * tc.translateMix;
      }
      if (tc.scaleMix > 0.0f) {
        const float sx = (tc.relative ? lp.scaleX : 1.0f) * (tlp.scaleX + tc.offsetScaleX);
        const float sy = (tc.relative ? lp.scaleY : 1.0f) * (tlp.scaleY + tc.offsetScaleY);
        lp.scaleX += (sx - lp.scaleX) * tc.scaleMix;
        lp.scaleY += (sy - lp.scaleY) * tc.scaleMix;
      }
      if (tc.shearMix > 0.0f) {
        const float sh = (tc.relative ? lp.shearY : 0.0f) + tlp.shearY + tc.offsetShearY;
        lp.shearY += (sh - lp.shearY) * tc.shearMix;
      }
      UpdateSubtreeWorld(bIdx);
    } else {
      // World-space transform constraint
      SkinBoneMatrix2D& bw = worldMats_[static_cast<size_t>(bIdx)];
      if (tc.rotateMix > 0.0f) {
        const float curR = std::atan2(bw.c, bw.a) * kRadToDeg;
        const float tarR = std::atan2(tw.c, tw.a) * kRadToDeg + tc.offsetRotation;
        const float delta = tc.relative ? tarR : WrapAngleDeg(tarR - curR);
        lp.rotation += delta * tc.rotateMix;
        UpdateSubtreeWorld(bIdx);
      }
      if (tc.translateMix > 0.0f) {
        const float tarX = tw.tx + tc.offsetX;
        const float tarY = tw.ty + tc.offsetY;
        if (bones_[static_cast<size_t>(bIdx)].parentIndex >= 0) {
          const auto invP = worldMats_[static_cast<size_t>(bones_[static_cast<size_t>(bIdx)].parentIndex)].Inverted();
          float lx = 0.0f, ly = 0.0f;
          invP.TransformPoint(tarX, tarY, lx, ly);
          lp.x += (lx - lp.x) * tc.translateMix;
          lp.y += (ly - lp.y) * tc.translateMix;
        } else {
          lp.x += (tarX - lp.x) * tc.translateMix;
          lp.y += (tarY - lp.y) * tc.translateMix;
        }
        UpdateSubtreeWorld(bIdx);
      }
    }
  }
}

float SkeletonRuntime::SampleScalarTrack(const std::vector<ScalarKeyframe>& keys, float t, float defaultVal) {
  if (keys.empty()) return defaultVal;
  if (keys.size() == 1 || t <= keys.front().t) return keys.front().v;
  if (t >= keys.back().t) return keys.back().v;

  // Binary search for segment [i, i+1]
  size_t lo = 0;
  size_t hi = keys.size() - 1;
  while (lo + 1 < hi) {
    const size_t mid = (lo + hi) >> 1;
    if (keys[mid].t <= t) lo = mid;
    else hi = mid;
  }
  const auto& k0 = keys[lo];
  const auto& k1 = keys[hi];
  if (k0.curve == KeyCurveType::Stepped || k1.t <= k0.t + 1e-6f) {
    return k0.v;
  }
  float u = (t - k0.t) / (k1.t - k0.t);
  if (k0.curve == KeyCurveType::EaseInOut) {
    u = u * u * (3.0f - 2.0f * u);
  } else if (k0.curve == KeyCurveType::Bezier) {
    u = EvalCubicBezierCurve(u, k0.cx1, k0.cy1, k0.cx2, k0.cy2);
  }
  return k0.v + (k1.v - k0.v) * u;
}

std::string SkeletonRuntime::SampleSlotTrack(
    const std::vector<SlotKeyframe>& keys,
    float t,
    const std::string& fallback) {
  if (keys.empty() || t < keys.front().t) return fallback;
  std::string out = keys.front().attachment;
  for (const auto& k : keys) {
    if (k.t <= t + 1e-5f) out = k.attachment;
    else break;
  }
  return out;
}

bool SkeletonRuntime::Solve(float dt, ParamValues& ioParams, bool forceDirty) {
  if (!hasSkeleton_) return false;

  // 1. Advance active clip timeline
  const SkeletonClipDef* clip = nullptr;
  if (activeClipIndex_ >= 0 && static_cast<size_t>(activeClipIndex_) < clips_.size()) {
    clip = &clips_[static_cast<size_t>(activeClipIndex_)];
    if (clipPlaying_ && dt > 0.0f) {
      clipTime_ += dt * clipSpeed_;
      if (clip->duration > 1e-4f) {
        if (clipLoop_) {
          clipTime_ = std::fmod(clipTime_, clip->duration);
          if (clipTime_ < 0.0f) clipTime_ += clip->duration;
        } else if (clipTime_ >= clip->duration) {
          clipTime_ = clip->duration;
          clipPlaying_ = false;
        }
      }
      stateDirty_ = true;
    }
  }

  // Apply clip Live2D parameter tracks (so Spine clips can also drive head/expressions!)
  if (clip && clipWeight_ > 1e-4f) {
    for (const auto& pt : clip->paramTracks) {
      const float val = SampleScalarTrack(pt.frames, clipTime_, ioParams[pt.param]);
      ioParams[pt.param] += (val - ioParams[pt.param]) * clipWeight_;
    }
  }

  // 2. Initialize bone local poses from setup pose
  const size_t n = bones_.size();
  for (size_t i = 0; i < n; ++i) {
    const auto& bd = bones_[i];
    localPoses_[i] = {bd.x, bd.y, bd.rotation, bd.scaleX, bd.scaleY, bd.shearX, bd.shearY};
  }

  // 3. Apply active clip bone tracks (Spine tracks are relative offsets to setup pose!)
  if (clip && clipWeight_ > 1e-4f) {
    for (const auto& bt : clip->boneTracks) {
      if (bt.boneIndex < 0 || static_cast<size_t>(bt.boneIndex) >= n) continue;
      auto& lp = localPoses_[static_cast<size_t>(bt.boneIndex)];
      if (!bt.rotate.empty()) lp.rotation += SampleScalarTrack(bt.rotate, clipTime_, 0.0f) * clipWeight_;
      if (!bt.translateX.empty()) lp.x += SampleScalarTrack(bt.translateX, clipTime_, 0.0f) * clipWeight_;
      if (!bt.translateY.empty()) lp.y += SampleScalarTrack(bt.translateY, clipTime_, 0.0f) * clipWeight_;
      if (!bt.scaleX.empty()) {
        const float sx = SampleScalarTrack(bt.scaleX, clipTime_, 1.0f);
        lp.scaleX *= 1.0f + (sx - 1.0f) * clipWeight_;
      }
      if (!bt.scaleY.empty()) {
        const float sy = SampleScalarTrack(bt.scaleY, clipTime_, 1.0f);
        lp.scaleY *= 1.0f + (sy - 1.0f) * clipWeight_;
      }
      if (!bt.shearX.empty()) lp.shearX += SampleScalarTrack(bt.shearX, clipTime_, 0.0f) * clipWeight_;
      if (!bt.shearY.empty()) lp.shearY += SampleScalarTrack(bt.shearY, clipTime_, 0.0f) * clipWeight_;
    }
  }

  // 4. Apply Live2D Parameter -> Bone bindings
  for (size_t i = 0; i < n; ++i) {
    const auto& bindings = bones_[i].paramBindings;
    if (bindings.empty()) continue;
    auto& lp = localPoses_[i];
    for (const auto& pb : bindings) {
      float delta = ioParams[pb.param] * pb.scale + pb.offset;
      if (pb.clamp) delta = ClampF(delta, pb.minVal, pb.maxVal);
      switch (pb.channel) {
        case BoneChannel::X: lp.x += delta; break;
        case BoneChannel::Y: lp.y += delta; break;
        case BoneChannel::Rotation: lp.rotation += delta; break;
        case BoneChannel::ScaleX: lp.scaleX *= (1.0f + delta); break;
        case BoneChannel::ScaleY: lp.scaleY *= (1.0f + delta); break;
        case BoneChannel::ShearX: lp.shearX += delta; break;
        case BoneChannel::ShearY: lp.shearY += delta; break;
      }
    }
  }

  // 5. Apply live runtime bone overrides (from Studio / CLI / MCP / interactive gizmo)
  for (const auto& [bIdx, ov] : boneOverrides_) {
    if (bIdx < 0 || static_cast<size_t>(bIdx) >= n) continue;
    auto& lp = localPoses_[static_cast<size_t>(bIdx)];
    if (ov.hasX) lp.x = ov.x;
    if (ov.hasY) lp.y = ov.y;
    if (ov.hasRotation) lp.rotation = ov.rotation;
    if (ov.hasScaleX) lp.scaleX = ov.scaleX;
    if (ov.hasScaleY) lp.scaleY = ov.scaleY;
  }

  // 6. Forward Kinematics pass (topological order)
  for (size_t i = 0; i < n; ++i) {
    UpdateBoneWorld(static_cast<int>(i));
  }

  // 7. Solve 1-Bone & 2-Bone IK Constraints
  for (const auto& ik : ikConstraints_) {
    float mix = ik.mix;
    int bend = ik.bendDirection;
    auto it = ikOverrides_.find(ik.id);
    if (it != ikOverrides_.end()) {
      if (it->second.hasMix) mix = it->second.mix;
      if (it->second.hasBend) bend = it->second.bendDirection;
    }
    SolveIkConstraint(ik, mix, bend);
  }

  // 8. Solve Transform Constraints
  for (const auto& tc : transformConstraints_) {
    SolveTransformConstraint(tc);
  }

  // 9. Resolve active Slot attachments (default -> active skin -> active clip -> live overrides)
  activeSlots_.clear();
  for (const auto& sl : slots_) {
    activeSlots_[sl.id] = sl.defaultAttachment;
  }
  if (!activeSkinId_.empty()) {
    auto it = skinIndexById_.find(activeSkinId_);
    if (it != skinIndexById_.end()) {
      for (const auto& [slotId, att] : skins_[static_cast<size_t>(it->second)].slotAttachments) {
        activeSlots_[slotId] = att;
      }
    }
  }
  if (clip) {
    for (const auto& st : clip->slotTracks) {
      const std::string cur = activeSlots_.count(st.slotId) ? activeSlots_[st.slotId] : "";
      activeSlots_[st.slotId] = SampleSlotTrack(st.frames, clipTime_, cur);
    }
  }
  for (const auto& [slotId, att] : slotOverrides_) {
    activeSlots_[slotId] = att;
  }

  // 10. Compute bind-to-world delta matrices & detect whether pose actually changed
  bool changed = forceDirty || stateDirty_ || (activeSlots_ != prevActiveSlots_);
  for (size_t i = 0; i < n; ++i) {
    deltaMats_[i] = SkinBoneMatrix2D::Multiply(worldMats_[i], invSetupWorldMats_[i]);
    if (!changed) {
      const auto& a = worldMats_[i];
      const auto& b = prevWorldMats_[i];
      if (std::fabs(a.a - b.a) > 1e-4f || std::fabs(a.b - b.b) > 1e-4f ||
          std::fabs(a.c - b.c) > 1e-4f || std::fabs(a.d - b.d) > 1e-4f ||
          std::fabs(a.tx - b.tx) > 1e-3f || std::fabs(a.ty - b.ty) > 1e-3f) {
        changed = true;
      }
    }
  }

  if (changed) {
    prevWorldMats_ = worldMats_;
    prevActiveSlots_ = activeSlots_;
    poseVersion_++;
  }
  stateDirty_ = false;
  return changed;
}

bool SkeletonRuntime::IsPartAttachmentVisible(
    const std::string& slotId,
    const std::string& attachmentId) const {
  if (!hasSkeleton_ || slotId.empty()) return true;
  auto it = activeSlots_.find(slotId);
  if (it == activeSlots_.end()) return true;
  if (it->second.empty()) return false;
  return attachmentId.empty() || it->second == attachmentId;
}

void SkeletonRuntime::BuildAutoChainSkinning(
    const std::vector<std::string>& boneIds,
    float falloff,
    const float* baseX,
    const float* baseY,
    size_t vertCount,
    std::vector<uint16_t>& bIdx0, std::vector<uint16_t>& bIdx1,
    std::vector<uint16_t>& bIdx2, std::vector<uint16_t>& bIdx3,
    std::vector<float>& lx0, std::vector<float>& ly0, std::vector<float>& w0,
    std::vector<float>& lx1, std::vector<float>& ly1, std::vector<float>& w1,
    std::vector<float>& lx2, std::vector<float>& ly2, std::vector<float>& w2,
    std::vector<float>& lx3, std::vector<float>& ly3, std::vector<float>& w3) const {
  const size_t pad = (vertCount + 7u) & ~size_t(7u);
  bIdx0.assign(pad, 0); bIdx1.assign(pad, 0); bIdx2.assign(pad, 0); bIdx3.assign(pad, 0);
  lx0.assign(pad, 0.0f); ly0.assign(pad, 0.0f); w0.assign(pad, 0.0f);
  lx1.assign(pad, 0.0f); ly1.assign(pad, 0.0f); w1.assign(pad, 0.0f);
  lx2.assign(pad, 0.0f); ly2.assign(pad, 0.0f); w2.assign(pad, 0.0f);
  lx3.assign(pad, 0.0f); ly3.assign(pad, 0.0f); w3.assign(pad, 0.0f);

  std::vector<int> chainIdx;
  chainIdx.reserve(boneIds.size());
  for (const auto& bid : boneIds) {
    int bi = FindBoneIndex(bid);
    if (bi >= 0) chainIdx.push_back(bi);
  }
  if (chainIdx.empty() || vertCount == 0) return;

  // Build world-space segments (origin -> tip) for each bone in chain at setup pose
  struct Seg {
    int boneIdx;
    float ax, ay, bx, by;
    float sigma2;
  };
  std::vector<Seg> segs;
  segs.reserve(chainIdx.size());
  const float safeFalloff = std::max(0.25f, falloff);

  for (size_t k = 0; k < chainIdx.size(); ++k) {
    const int bi = chainIdx[k];
    const auto& wm = setupWorldMats_[static_cast<size_t>(bi)];
    float bx = wm.tx, by = wm.ty;
    if (bones_[static_cast<size_t>(bi)].length > 1.0f) {
      wm.TransformPoint(bones_[static_cast<size_t>(bi)].length, 0.0f, bx, by);
    } else if (k + 1 < chainIdx.size()) {
      const auto& nextW = setupWorldMats_[static_cast<size_t>(chainIdx[k + 1])];
      bx = nextW.tx;
      by = nextW.ty;
    } else {
      bx = wm.tx + 24.0f;
      by = wm.ty;
    }
    const float segLen = std::max(12.0f, std::hypot(bx - wm.tx, by - wm.ty));
    const float sigma = segLen * 0.55f * safeFalloff;
    segs.push_back({bi, wm.tx, wm.ty, bx, by, sigma * sigma});
  }

  std::vector<std::pair<float, int>> scores(segs.size());
  for (size_t vi = 0; vi < vertCount; ++vi) {
    const float vx = baseX[vi];
    const float vy = baseY[vi];
    for (size_t s = 0; s < segs.size(); ++s) {
      const float d2 = PointSegmentDistSq(vx, vy, segs[s].ax, segs[s].ay, segs[s].bx, segs[s].by);
      const float weight = 1.0f / (1.0f + (d2 / std::max(1.0f, segs[s].sigma2)) * 2.5f);
      scores[s] = {weight, segs[s].boneIdx};
    }
    std::sort(scores.begin(), scores.end(),
              [](const auto& a, const auto& b) { return a.first > b.first; });

    const size_t keep = std::min<size_t>(4, scores.size());
    float sumW = 0.0f;
    for (size_t k = 0; k < keep; ++k) sumW += scores[k].first;
    const float invSum = sumW > 1e-6f ? (1.0f / sumW) : 1.0f;

    uint16_t* idPtr[4] = {&bIdx0[vi], &bIdx1[vi], &bIdx2[vi], &bIdx3[vi]};
    float* lxPtr[4] = {&lx0[vi], &lx1[vi], &lx2[vi], &lx3[vi]};
    float* lyPtr[4] = {&ly0[vi], &ly1[vi], &ly2[vi], &ly3[vi]};
    float* wPtr[4] = {&w0[vi], &w1[vi], &w2[vi], &w3[vi]};

    for (size_t k = 0; k < keep; ++k) {
      const int bi = scores[k].second;
      *idPtr[k] = static_cast<uint16_t>(bi);
      *wPtr[k] = scores[k].first * invSum;
      invSetupWorldMats_[static_cast<size_t>(bi)].TransformPoint(vx, vy, *lxPtr[k], *lyPtr[k]);
    }
  }
}

void SkeletonRuntime::BuildOverlaySegments(std::vector<SkeletonOverlaySegment>& outSegs) const {
  outSegs.clear();
  if (!hasSkeleton_) return;

  // Identify IK targets so we draw diamonds around them
  std::unordered_map<int, bool> ikTargetMap;
  for (const auto& ik : ikConstraints_) {
    if (ik.targetIndex >= 0) ikTargetMap[ik.targetIndex] = true;
  }

  for (size_t i = 0; i < bones_.size(); ++i) {
    const auto& bd = bones_[i];
    const auto& wm = worldMats_[i];
    const bool isTarget = ikTargetMap.count(static_cast<int>(i)) > 0;

    if (isTarget) {
      const float r = 10.0f;
      outSegs.push_back({wm.tx, wm.ty - r, wm.tx + r, wm.ty, true});
      outSegs.push_back({wm.tx + r, wm.ty, wm.tx, wm.ty + r, true});
      outSegs.push_back({wm.tx, wm.ty + r, wm.tx - r, wm.ty, true});
      outSegs.push_back({wm.tx - r, wm.ty, wm.tx, wm.ty - r, true});
      continue;
    }

    // Bone wedge from origin to tip (if length > 2)
    if (bd.length > 2.0f) {
      float tipX = 0.0f, tipY = 0.0f;
      wm.TransformPoint(bd.length, 0.0f, tipX, tipY);
      const float dx = tipX - wm.tx;
      const float dy = tipY - wm.ty;
      const float len = std::max(1.0f, std::hypot(dx, dy));
      const float halfW = ClampF(len * 0.08f, 3.0f, 10.0f);
      const float nx = -dy / len * halfW;
      const float ny = dx / len * halfW;
      const float midX = wm.tx + dx * 0.16f;
      const float midY = wm.ty + dy * 0.16f;
      outSegs.push_back({wm.tx, wm.ty, midX + nx, midY + ny, false});
      outSegs.push_back({wm.tx, wm.ty, midX - nx, midY - ny, false});
      outSegs.push_back({midX + nx, midY + ny, tipX, tipY, false});
      outSegs.push_back({midX - nx, midY - ny, tipX, tipY, false});
    } else if (bd.parentIndex >= 0) {
      const auto& pw = worldMats_[static_cast<size_t>(bd.parentIndex)];
      outSegs.push_back({pw.tx, pw.ty, wm.tx, wm.ty, false});
    }

    // Small joint cross
    const float jr = 4.5f;
    outSegs.push_back({wm.tx - jr, wm.ty, wm.tx + jr, wm.ty, false});
    outSegs.push_back({wm.tx, wm.ty - jr, wm.tx, wm.ty + jr, false});
  }
}

nlohmann::json SkeletonRuntime::GetStatusJson() const {
  using json = nlohmann::json;
  json bonesArr = json::array();
  for (size_t i = 0; i < bones_.size(); ++i) {
    bonesArr.push_back({
        {"id", bones_[i].id},
        {"parent", bones_[i].parent},
        {"length", bones_[i].length},
        {"local", {
            {"x", localPoses_[i].x},
            {"y", localPoses_[i].y},
            {"rotation", localPoses_[i].rotation},
            {"scaleX", localPoses_[i].scaleX},
            {"scaleY", localPoses_[i].scaleY},
        }},
        {"world", {
            {"x", worldMats_[i].tx},
            {"y", worldMats_[i].ty},
        }},
    });
  }

  json ikArr = json::array();
  for (const auto& ik : ikConstraints_) {
    float mix = ik.mix;
    int bend = ik.bendDirection;
    auto it = ikOverrides_.find(ik.id);
    if (it != ikOverrides_.end()) {
      if (it->second.hasMix) mix = it->second.mix;
      if (it->second.hasBend) bend = it->second.bendDirection;
    }
    ikArr.push_back({
        {"id", ik.id},
        {"bones", ik.bones},
        {"target", ik.target},
        {"mix", mix},
        {"bendDirection", bend},
    });
  }

  json slotsObj = json::object();
  for (const auto& sl : slots_) {
    slotsObj[sl.id] = {
        {"active", activeSlots_.count(sl.id) ? activeSlots_.at(sl.id) : sl.defaultAttachment},
        {"attachments", sl.attachments},
    };
  }

  json skinsArr = json::array();
  for (const auto& sk : skins_) {
    skinsArr.push_back({{"id", sk.id}, {"name", sk.name.empty() ? sk.id : sk.name}});
  }

  json clipsArr = json::array();
  for (const auto& cl : clips_) {
    clipsArr.push_back({
        {"id", cl.id},
        {"name", cl.name.empty() ? cl.id : cl.name},
        {"duration", cl.duration},
        {"loop", cl.loop},
    });
  }

  return {
      {"present", hasSkeleton_},
      {"hasSkeleton", hasSkeleton_},
      {"boneCount", bones_.size()},
      {"ikCount", ikConstraints_.size()},
      {"transformConstraintCount", transformConstraints_.size()},
      {"slotCount", slots_.size()},
      {"activeSkin", activeSkinId_},
      {"skins", skinsArr},
      {"slots", slotsObj},
      {"activeClip", (activeClipIndex_ >= 0 && static_cast<size_t>(activeClipIndex_) < clips_.size())
                         ? clips_[static_cast<size_t>(activeClipIndex_)].id
                         : ""},
      {"clipPlaying", clipPlaying_},
      {"clipTime", clipTime_},
      {"clipSpeed", clipSpeed_},
      {"clipLoop", clipLoop_},
      {"clips", clipsArr},
      {"ikConstraints", ikArr},
      {"bones", bonesArr},
  };
}

bool SkeletonRuntime::PatchFromJson(const nlohmann::json& patch, std::string* outError) {
  if (!hasSkeleton_) {
    if (outError) *outError = "MODEL_HAS_NO_SKELETON";
    return false;
  }
  if (!patch.is_object()) {
    if (outError) *outError = "PATCH_NOT_OBJECT";
    return false;
  }

  if (patch.value("reset", false)) {
    boneOverrides_.clear();
    ikOverrides_.clear();
    slotOverrides_.clear();
    stateDirty_ = true;
  }

  if (patch.contains("skin") && patch["skin"].is_string()) {
    const std::string skId = patch["skin"].get<std::string>();
    if (skId.empty() || skinIndexById_.count(skId)) {
      activeSkinId_ = skId;
      slotOverrides_.clear();
      stateDirty_ = true;
    } else {
      if (outError) *outError = "UNKNOWN_SKIN:" + skId;
      return false;
    }
  }

  if (patch.contains("slots") && patch["slots"].is_object()) {
    for (auto it = patch["slots"].begin(); it != patch["slots"].end(); ++it) {
      if (it.value().is_string()) {
        slotOverrides_[it.key()] = it.value().get<std::string>();
        stateDirty_ = true;
      } else if (it.value().is_null()) {
        slotOverrides_[it.key()] = "";
        stateDirty_ = true;
      }
    }
  }

  if (patch.contains("bones") && patch["bones"].is_object()) {
    for (auto it = patch["bones"].begin(); it != patch["bones"].end(); ++it) {
      int bi = FindBoneIndex(it.key());
      if (bi < 0) continue;
      if (it.value().is_null()) {
        boneOverrides_.erase(bi);
        stateDirty_ = true;
        continue;
      }
      if (!it.value().is_object()) continue;
      auto& ov = boneOverrides_[bi];
      const auto& v = it.value();
      if (v.contains("x") && v["x"].is_number()) { ov.hasX = true; ov.x = v["x"].get<float>(); }
      if (v.contains("y") && v["y"].is_number()) { ov.hasY = true; ov.y = v["y"].get<float>(); }
      if (v.contains("rotation") && v["rotation"].is_number()) { ov.hasRotation = true; ov.rotation = v["rotation"].get<float>(); }
      if (v.contains("scaleX") && v["scaleX"].is_number()) { ov.hasScaleX = true; ov.scaleX = v["scaleX"].get<float>(); }
      if (v.contains("scaleY") && v["scaleY"].is_number()) { ov.hasScaleY = true; ov.scaleY = v["scaleY"].get<float>(); }
      stateDirty_ = true;
    }
  }

  if (patch.contains("ik") && patch["ik"].is_object()) {
    for (auto it = patch["ik"].begin(); it != patch["ik"].end(); ++it) {
      if (!it.value().is_object()) continue;
      auto& ov = ikOverrides_[it.key()];
      const auto& v = it.value();
      if (v.contains("mix") && v["mix"].is_number()) {
        ov.hasMix = true;
        ov.mix = ClampF(v["mix"].get<float>(), 0.0f, 1.0f);
      }
      if (v.contains("bendDirection") && v["bendDirection"].is_number()) {
        ov.hasBend = true;
        ov.bendDirection = v["bendDirection"].get<int>() >= 0 ? 1 : -1;
      }
      // Convenience: allow setting targetX/targetY directly on the IK constraint's target bone!
      if (v.contains("targetX") || v.contains("targetY")) {
        for (const auto& ik : ikConstraints_) {
          if (ik.id == it.key() && ik.targetIndex >= 0) {
            auto& bov = boneOverrides_[ik.targetIndex];
            if (v.contains("targetX") && v["targetX"].is_number()) {
              bov.hasX = true;
              bov.x = v["targetX"].get<float>();
            }
            if (v.contains("targetY") && v["targetY"].is_number()) {
              bov.hasY = true;
              bov.y = v["targetY"].get<float>();
            }
            break;
          }
        }
      }
      stateDirty_ = true;
    }
  }

  return true;
}

bool SkeletonRuntime::ControlClipFromJson(const nlohmann::json& cmd, std::string* outError) {
  if (!hasSkeleton_) {
    if (outError) *outError = "MODEL_HAS_NO_SKELETON";
    return false;
  }
  if (!cmd.is_object()) {
    if (outError) *outError = "CLIP_CMD_NOT_OBJECT";
    return false;
  }

  const std::string cid = cmd.contains("id") && cmd["id"].is_string()
      ? cmd["id"].get<std::string>()
      : (cmd.contains("name") && cmd["name"].is_string() ? cmd["name"].get<std::string>() : "");
  const std::string action = cmd.value("action", !cid.empty() ? "play" : "status");
  if (action == "stop") {
    activeClipIndex_ = -1;
    clipPlaying_ = false;
    clipTime_ = 0.0f;
    stateDirty_ = true;
    return true;
  }
  if (action == "pause") {
    clipPlaying_ = false;
    stateDirty_ = true;
    return true;
  }
  if (action == "resume") {
    if (activeClipIndex_ >= 0) clipPlaying_ = true;
    stateDirty_ = true;
    return true;
  }
  if (action == "seek") {
    if (cmd.contains("time") && cmd["time"].is_number()) {
      clipTime_ = std::max(0.0f, cmd["time"].get<float>());
      stateDirty_ = true;
    }
    return true;
  }

  if (!cid.empty()) {
    auto it = clipIndexById_.find(cid);
    if (it == clipIndexById_.end()) {
      if (outError) *outError = "UNKNOWN_CLIP:" + cid;
      return false;
    }
    activeClipIndex_ = it->second;
    clipLoop_ = cmd.value("loop", clips_[static_cast<size_t>(activeClipIndex_)].loop);
    clipSpeed_ = cmd.value("speed", 1.0f);
    clipWeight_ = ClampF(cmd.value("weight", 1.0f), 0.0f, 1.0f);
    clipTime_ = cmd.value("time", 0.0f);
    clipPlaying_ = cmd.value("playing", true);
    stateDirty_ = true;
    return true;
  }

  return true;
}

}  // namespace langrig
