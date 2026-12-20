#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "langrig_hair_keyforms.hpp"
#include "langrig_types.hpp"

namespace langrig {

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kMainPassMinOpacity = 0.004f;
inline constexpr float kBangsEffectMinOpacity = 0.02f;
inline constexpr float kCrownDepthX = 0.38f;
inline constexpr float kCrownDepthY = 0.68f;
inline constexpr float kCrownPerspective = 0.048f;

// Basic math
float ClampF(float v, float lo, float hi);
float Clamp01(float v);
float SmoothStep01(float edge0, float edge1, float x);
float SoftClamp(float value, float limit, float kneeRatio = 0.68f);

// Bezier warps
void EvalCubicWarpDelta(
    float u,
    float v,
    const std::array<float, 16>& gridDx,
    const std::array<float, 16>& gridDy,
    float& outDx,
    float& outDy);
float EvalBezierPath1D(float u, float p0, float p1, float p2, float p3);

// Part role classification & hashes
struct ClassifiedPart {
  PartRole role = PartRole::FALLBACK_BODY;
  float sideSign = 0.0f;
  bool isExactId = false;
};

bool IsTongueOutPartId(std::string_view id);
bool IsInnerTonguePartId(std::string_view id);
bool IsCavityTonguePartId(std::string_view id);
bool IsClosedEyePartId(std::string_view id);
bool IsStarryEyePartId(std::string_view id);
bool IsTailPartId(std::string_view id);
float NormalizeManifestPartOpacity(std::string_view id, float rawOpacity);
ClassifiedPart ClassifyPartRole(const PartMeta& meta);
bool IsHeadAttachedRole(PartRole role);
bool IsHead9AxisEligiblePart(const PartMeta& meta);
float HashIdToPhase(std::string_view id);
HairKind HairKindOf(PartRole role);

// Hair roots
struct HairRootBand {
  bool valid = false;
  float fixedUntil = 0.0f;
  float freeFrom = 0.0f;
};

HairRootBand ComputeHairRootBand(
    const PartRect* bangs,
    const PartRect* back,
    float eyeY);
float ComputeHairRootWeight(const HairRootBand& band, float y, float strandV);
float DampInwardHairSway(float raw, float sideSign, float inwardCap = 0.22f);

// Eye gaze & opacity
EyeGazeConfig ResolveEyeGazeConfig(
    const std::optional<EyeGazeConfig>& customEyeGaze,
    bool hasIndependentPupil);
float ResolveStarryEyeGazeX(
    const std::optional<EyeGazeConfig>& customEyeGaze,
    bool hasIndependentPupil);
float ResolveStarryEyeGazeY(
    const std::optional<EyeGazeConfig>& customEyeGaze,
    bool hasIndependentPupil);
float ResolveSideEyeGaze(float base, float diff, bool isLeftPart);
float ComputeClosedEyeOpacity(float baseOpacity, float eyeClosedFactor);
float ComputeStarryEyeOpacity(
    float baseOpacity,
    float starryParam,
    float eyeClosedFactor,
    float eyeOpenVal);

// VBridger mouth & nose helpers
float ComputeMouthPressOpacityScale(float mouthPress);
float ComputeMouthTeethOpacityFactor(
    float mouthPucker,
    float mouthFunnel,
    float mouthPress,
    float mouthUpperUp);
float ComputeFineMouthScaleY(
    float mouthOpen,
    float mouthFunnel,
    float mouthPucker,
    float mouthPress,
    float mouthUpperUp,
    float mouthLowerDown);
float ComputeFineMouthCavityDeltaY(
    float u,
    float v,
    float mouthShrug,
    float mouthUpperUp,
    float mouthLowerDown);
void ComputeNoseSneerLocal(
    float x,
    float y,
    float boxCx,
    float boxCy,
    float noseSneer,
    float& outX,
    float& outY);
float ComputeNoseSneerTipLiftY(float noseSneer);

// Tongue out helpers
float ComputeTongueMouthOpenFloor(float tongueOut, float minOpen = 0.30f);
float ComputeTonguePoutDamping(float tongueOut);
float ComputeTongueOutPartOpacity(float baseOpacity, float tongueOut, float openAlpha);
float ComputeInnerTongueOpacity(
    float baseOpacity,
    float openAlpha,
    float poutBlend,
    float tongueOut,
    bool hasDedicatedTongueOut,
    bool isClipped,
    bool hasOverLipFallback);
float ComputeTongueFallbackPassOpacity(float baseOpacity, float tongueOut, float openAlpha);
void ApplyTongueProtrusionDelta(
    float x,
    float y,
    float v,
    const PartRect& bounds,
    float mouthShiftX,
    float mouthX,
    float tongueOut,
    float& outX,
    float& outY);
void DeformTongueVertex(
    float x,
    float y,
    float u,
    float v,
    const PartRect& bounds,
    float mouthScaleX,
    float mouthShiftX,
    float mouthOpen,
    float mouthPucker,
    float mouthX,
    float tongueOut,
    bool isDedicatedOut,
    float& outX,
    float& outY);

// Continuous single-mouth bend
struct MouthBendEdges {
  bool valid = false;
  PartRect bounds;
  int w = 0;
  std::vector<float> top;
  std::vector<float> bot;
  int i0 = 0;
  int i1 = 0;
  float xLeft = 0.0f;
  float xRight = 0.0f;
  float cx = 0.0f;
  float hw = 1.0f;
  float seamY = 0.0f;
  float closedCenterY = 0.0f;
};

struct MouthBendKinematics {
  float scaleX = 1.0f;
  float sTop = 0.0f;
  float sBot = 0.0f;
  float open = 0.0f;
  float openAlpha = 0.0f;
  float lowerLipAlpha = 0.0f;
  float form = 0.0f;
  float roundness = 0.0f;
  float press = 0.0f;
  float pressScale = 1.0f;
  float shrug = 0.0f;
  float mouthX = 0.0f;
  float shiftX = 0.0f;
};

MouthBendEdges ComputeMouthEdgesFromAlpha(
    const AlphaMap& cavityAlpha,
    const PartRect& cavityBounds,
    const AlphaMap* closedAlpha,
    const PartRect* closedBounds);
void ComputeMouthBendKinematics(
    float mouthOpen,
    float mouthForm,
    float mouthFunnel,
    float mouthPucker,
    float mouthX,
    float mouthPress,
    float mouthShrug,
    float mouthUpperUp,
    float mouthLowerDown,
    MouthBendKinematics& out);
float ComputeMouthBendSeamDy(float u, const MouthBendKinematics& k);
float SampleMouthEdgeY(const MouthBendEdges& edges, float x, bool bottom);
void DeformMouthBendTongueOut(
    float x,
    float y,
    float v,
    const MouthBendEdges& edges,
    const MouthBendKinematics& k,
    float tongueOut,
    const PartRect* tongueBounds,
    float& outX,
    float& outY);
void DeformMouthBendFallbackTongue(
    float x,
    float y,
    float v,
    const PartRect& bounds,
    const MouthBendEdges& edges,
    const MouthBendKinematics& k,
    float tongueOut,
    float& outX,
    float& outY);
std::vector<float> InsertAxisBreak(
    const std::vector<float>* existing,
    int baseCount,
    float vTarget,
    float eps = 0.008f);

// Head 9-axis & body 6DoF
bool InterpolateHead9AxisGrid(
    const Head9AxisGridSet& gridSet,
    float axNorm,
    float ayNorm,
    std::array<float, 16>& outDx,
    std::array<float, 16>& outDy);
float EvaluateAngleOpacity(
    const PartAngleOpacity& rule,
    float angleXDeg,
    float angleYDeg,
    bool active9Axis);
float ComputeEffectivePartZIndex(
    float baseZIndex,
    const std::optional<PartZShiftByAngleX>& zShift,
    float angleXDeg,
    bool active9Axis);

struct Body6DofFrame {
  bool active = false;
  float posX = 0.0f;
  float posY = 0.0f;
  float posZ = 0.0f;
  float canvasW = 1.0f;
  float canvasH = 1.0f;
  float pivotX = 0.5f;
  float pivotY = 0.88f;
  float focusY = 0.4f;
  float upperSpan = 1.0f;
};

void PrepareBody6DofFrame(
    Body6DofFrame& out,
    float posX,
    float posY,
    float posZ,
    float canvasW,
    float canvasH,
    float bodyPivotX,
    float bodyPivotY,
    float neckBaseY,
    float upperSpan);
float ProjectBody6DofPoint(
    const Body6DofFrame& frame,
    float x,
    float y,
    float& outX,
    float& outY,
    float weight = 1.0f);

// Grip binding
struct GripGridMesh {
  const std::vector<float>* positions = nullptr;
  int cols = 1;
  int rows = 1;
  std::vector<float> uBreaks;
  std::vector<float> vBreaks;
  PartRect bounds;
};

std::vector<float> GripAxisBreaks(
    const std::vector<float>* breaks,
    int count,
    float start,
    float length,
    float pivot,
    float grip);
void SampleGrid(const GripGridMesh& mesh, float px, float py, float& outX, float& outY);
void ApplyGripOffsetInPlace(
    std::vector<float>& deformed,
    const std::vector<float>& base,
    float rootX,
    float rootY,
    float gripX,
    float gripY,
    float dx,
    float dy);

// Outline distance (for mouthLine rigs)
std::vector<float> ComputeOutlineDistances(
    const AlphaMap& alpha,
    const PartRect& bounds,
    const std::vector<float>& verts);

// Expression frame (for rigs declaring expressionAxes)
struct ExpressionFrame {
  bool valid = false;
  float faceCos = 1.0f, faceSin = 0.0f;
  float closedCos = 1.0f, closedSin = 0.0f;
  float openCos = 1.0f, openSin = 0.0f;
  float mouthX = 0.0f, mouthY = 0.0f;
  float leftX = 0.0f, leftY = 0.0f;
  float rightX = 0.0f, rightY = 0.0f;
};

ExpressionFrame BuildExpressionFrame(const RigManifest& manifest);
bool IsExpressionMouthRole(PartRole role);
bool IsExpressionLidRole(PartRole role, bool lashBends);
void DeformExpressionMouthPoint(
    const ExpressionFrame& frame,
    PartRole role,
    float x,
    float y,
    float u,
    float v,
    float boundsHeight,
    float mouthOpen,
    float mouthForm,
    float mouthFunnel,
    float mouthPucker,
    float mouthX,
    float mouthPress,
    float mouthScaleX,
    float mouthScaleY,
    float mouthShiftX,
    float tongueOut,
    bool isFallbackTongue,
    float& outX,
    float& outY);
void DeformExpressionLidPoint(
    const ExpressionFrame& frame,
    PartRole role,
    bool isLeftPart,
    float x,
    float y,
    float u,
    float open,
    float smile,
    float axParallax,
    float eyeBlinkScale,
    float lashWiggle,
    float& outX,
    float& outY);

// 2.5D SkullSurface
struct FaceProfile {
  bool valid = false;
  float v0 = 0.0f;
  float step = 0.02f;
  std::vector<float> L;
  std::vector<float> R;
  float top = 0.0f;
  float bot = 1.0f;
  float width = 1.0f;
  float left = -0.5f;
  float right = 0.5f;
};

class SkullSurface {
 public:
  float chin = 1.0f;
  float mouth = 0.6f;
  float eyeAngle = 0.0f;
  bool active = false;
  float x = 0.0f;
  float y = 0.0f;
  const FaceProfile* profile = nullptr;
  float pivotU = 0.0f;
  float neckU = 0.0f;
  float neckV = 0.0f;
  bool crownSeal = false;

  void AnchorAt(float px, float py, float lift);
  void ClearAnchor();
  FaceProfile BuildProfile(const AlphaMap& alpha, const PartRect& b) const;
  void EdgesAt(float v, float& outL, float& outR) const;
  void Prepare(
      const RigManifest& m,
      float span,
      float yaw,
      float pitch,
      float turnRad,
      float turnSqueeze);
  float StrandWeight(float px, float py) const;
  void Project(float px, float py, PartRole role, bool feature);

 private:
  float cx_ = 0.0f;
  float cy_ = 0.0f;
  float c_ = 1.0f;
  float s_ = 0.0f;
  float size_ = 1.0f;
  float sinX_ = 0.0f;
  float cosX_ = 1.0f;
  float sinY_ = 0.0f;
  float cosY_ = 1.0f;
  float yaw_ = 0.0f;
  float pitch_ = 0.0f;
  float du_ = 0.0f;
  float dv_ = 0.0f;
  bool hasAnchor_ = false;
  float anchorU_ = 0.0f;
  float anchorV_ = 0.0f;

  static float Smooth(float t);
  void OffsetLevel(float u, float v, PartRole role);
  void Offset(float u, float v, PartRole role, bool feature);
};

// Coupled multi-stage pendulum chain (480Hz fixed substep + smooth C1 boundaries)
class MultiPendulumChain {
 public:
  MultiPendulumChain() = default;
  void Configure(
      const std::vector<PendulumNodeConfig>& configs,
      const PendulumAsymmetry& asym = {},
      const PendulumSoftLimits& limits = {});
  void Reset();
  void StepInto(
      float dt,
      float targetAngle,
      float rootImpulse,
      float stiffnessMult,
      float dampingMult,
      float* outStages);
  size_t NodeCount() const { return nodes_.size(); }

 private:
  struct NodeState {
    float angle = 0.0f;
    float vel = 0.0f;
    float prevAngle = 0.0f;
  };

  float StrandOutput(float y) const;

  std::vector<PendulumNodeConfig> configs_;
  std::vector<NodeState> nodes_;
  PendulumAsymmetry asym_{};
  PendulumSoftLimits limits_{};
  float pending_ = 0.0f;
  float pendingTarget_ = 0.0f;
  float pendingImpulse_ = 0.0f;
};

}  // namespace langrig
