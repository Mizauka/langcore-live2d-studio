#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "langrig_types.hpp"

namespace langrig {

// 32-byte aligned 2D affine transform (matches Spine Bone world matrix [a, b, tx; c, d, ty])
struct alignas(32) SkinBoneMatrix2D {
  float a = 1.0f;
  float b = 0.0f;
  float tx = 0.0f;
  float c = 0.0f;
  float d = 1.0f;
  float ty = 0.0f;
  float pad0 = 0.0f;
  float pad1 = 0.0f;

  inline void TransformPoint(float lx, float ly, float& outX, float& outY) const {
    outX = a * lx + b * ly + tx;
    outY = c * lx + d * ly + ty;
  }

  SkinBoneMatrix2D Inverted() const;
  static SkinBoneMatrix2D Multiply(const SkinBoneMatrix2D& lhs, const SkinBoneMatrix2D& rhs);
};

struct BoneLocalPose {
  float x = 0.0f;
  float y = 0.0f;
  float rotation = 0.0f;  // degrees
  float scaleX = 1.0f;
  float scaleY = 1.0f;
  float shearX = 0.0f;
  float shearY = 0.0f;
};

struct BoneOverride {
  bool hasX = false, hasY = false, hasRotation = false, hasScaleX = false, hasScaleY = false;
  float x = 0.0f, y = 0.0f, rotation = 0.0f, scaleX = 1.0f, scaleY = 1.0f;
};

struct IkOverride {
  bool hasMix = false;
  bool hasBend = false;
  float mix = 1.0f;
  int bendDirection = 1;
};

struct SkeletonOverlaySegment {
  float x0 = 0.0f, y0 = 0.0f;
  float x1 = 0.0f, y1 = 0.0f;
  bool isIkTarget = false;
};

class SkeletonRuntime {
 public:
  void Configure(const RigSkeletonSpec& spec);
  void Reset();

  bool HasSkeleton() const { return hasSkeleton_; }
  size_t BoneCount() const { return bones_.size(); }
  int FindBoneIndex(const std::string& id) const;

  // Advances active clip (if any), applies Live2D parameter bindings & overrides,
  // solves FK -> 1/2-Bone IK -> Transform Constraints, and computes world & delta matrices.
  // Returns true if any bone matrix or active slot attachment changed since previous solve.
  bool Solve(float dt, ParamValues& ioParams, bool forceDirty = false);

  const SkinBoneMatrix2D* WorldMatrices() const { return worldMats_.data(); }
  const SkinBoneMatrix2D* SetupWorldMatrices() const { return setupWorldMats_.data(); }
  const SkinBoneMatrix2D* InvSetupWorldMatrices() const { return invSetupWorldMats_.data(); }
  const SkinBoneMatrix2D* DeltaMatrices() const { return deltaMats_.data(); }
  const std::vector<BoneDef>& Bones() const { return bones_; }

  // Slot / attachment visibility query (returns true if part has no slot or matches active attachment)
  bool IsPartAttachmentVisible(const std::string& slotId, const std::string& attachmentId) const;

  // Automatically builds smooth capsule-weighted 4-bone LBS weights for a bone chain at setup pose
  void BuildAutoChainSkinning(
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
      std::vector<float>& lx3, std::vector<float>& ly3, std::vector<float>& w3) const;

  // Builds debug skeleton wireframe segments (bones + IK target diamonds) in canvas pixel space
  void BuildOverlaySegments(std::vector<SkeletonOverlaySegment>& outSegs) const;

  // Runtime Studio / Agent / CLI / MCP control methods
  nlohmann::json GetStatusJson() const;
  bool PatchFromJson(const nlohmann::json& patch, std::string* outError = nullptr);
  bool ControlClipFromJson(const nlohmann::json& cmd, std::string* outError = nullptr);

  bool IsClipPlaying() const { return activeClipIndex_ >= 0 && clipPlaying_; }
  uint64_t PoseVersion() const { return poseVersion_; }

 private:
  void UpdateBoneWorld(int idx);
  void UpdateSubtreeWorld(int rootIdx);
  void SolveIkConstraint(const IkConstraintDef& ik, float mixOverride, int bendOverride);
  void SolveTransformConstraint(const TransformConstraintDef& tc);
  static float SampleScalarTrack(const std::vector<ScalarKeyframe>& keys, float t, float defaultVal);
  static std::string SampleSlotTrack(const std::vector<SlotKeyframe>& keys, float t, const std::string& fallback);

  bool hasSkeleton_ = false;
  std::vector<BoneDef> bones_;
  std::unordered_map<std::string, int> boneIndexById_;
  std::vector<std::vector<int>> boneChildren_;
  std::vector<IkConstraintDef> ikConstraints_;
  std::vector<TransformConstraintDef> transformConstraints_;
  std::vector<SlotDef> slots_;
  std::unordered_map<std::string, int> slotIndexById_;
  std::vector<SkinDef> skins_;
  std::unordered_map<std::string, int> skinIndexById_;
  std::vector<SkeletonClipDef> clips_;
  std::unordered_map<std::string, int> clipIndexById_;

  std::vector<BoneLocalPose> localPoses_;
  std::vector<SkinBoneMatrix2D> setupWorldMats_;
  std::vector<SkinBoneMatrix2D> invSetupWorldMats_;
  std::vector<SkinBoneMatrix2D> worldMats_;
  std::vector<SkinBoneMatrix2D> prevWorldMats_;
  std::vector<SkinBoneMatrix2D> deltaMats_;

  // Live state: skin, slot overrides, bone/IK overrides, clip playback
  std::string activeSkinId_;
  std::unordered_map<std::string, std::string> slotOverrides_;
  std::unordered_map<std::string, std::string> activeSlots_;
  std::unordered_map<std::string, std::string> prevActiveSlots_;
  std::unordered_map<int, BoneOverride> boneOverrides_;
  std::unordered_map<std::string, IkOverride> ikOverrides_;

  int activeClipIndex_ = -1;
  bool clipPlaying_ = false;
  bool clipLoop_ = true;
  float clipTime_ = 0.0f;
  float clipSpeed_ = 1.0f;
  float clipWeight_ = 1.0f;
  bool stateDirty_ = true;
  uint64_t poseVersion_ = 0;
};

}  // namespace langrig
