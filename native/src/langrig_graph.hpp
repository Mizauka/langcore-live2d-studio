#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "langrig_types.hpp"
#include "langrig_zip.hpp"

namespace langrig {

enum class V2NodeType : uint8_t {
  Group = 0,
  MeshPart = 1,
  WarpDeformer = 2,
  Bone = 3,
};

enum class V2BindingProperty : uint8_t {
  TranslateX = 0,
  TranslateY,
  Rotation,
  ScaleX,
  ScaleY,
  Opacity,
  ZIndexOffset,
  MeshDelta,
  WarpGrid,
  IkMix,
  SlotAttachment,
};

enum class V2CombineMode : uint8_t {
  Add = 0,
  Multiply = 1,
  Override = 2,
};

struct V2Transform2D {
  float x = 0.0f;
  float y = 0.0f;
  float rotation = 0.0f;  // degrees
  float scaleX = 1.0f;
  float scaleY = 1.0f;
  float shearX = 0.0f;
  float shearY = 0.0f;
};

struct V2Affine2D {
  float a = 1.0f, b = 0.0f, tx = 0.0f;
  float c = 0.0f, d = 1.0f, ty = 0.0f;

  inline void TransformPoint(float px, float py, float& outX, float& outY) const {
    outX = a * px + b * py + tx;
    outY = c * px + d * py + ty;
  }

  static V2Affine2D Multiply(const V2Affine2D& l, const V2Affine2D& r);
  static V2Affine2D FromTransform(const V2Transform2D& t, float pivotX, float pivotY);
};

struct V2GraphNode {
  std::string id;
  V2NodeType type = V2NodeType::Group;
  std::string name;
  std::string nameZh;
  std::string parentId;
  int parentIndex = -1;
  bool visible = true;
  float opacity = 1.0f;
  float zIndex = 0.0f;
  LayerBlendMode blendMode = LayerBlendMode::Normal;
  bool blendModeExplicit = false;
  V2Transform2D baseTransform;
  float pivotX = 0.0f;
  float pivotY = 0.0f;
  PartRect bounds;
  std::vector<std::string> clipBy;
  bool clipInverted = false;

  // MeshPart fields
  std::string psdRelPath;
  std::string layerName;
  int meshCols = 4;
  int meshRows = 4;
  std::string slotId;
  std::string attachmentId;

  // WarpDeformer fields
  int warpCols = 0;
  int warpRows = 0;
  PartRect warpBounds;

  // Linked index into LangRigEngine::parts_ (for MeshPart nodes)
  int enginePartIndex = -1;
};

struct V2ParamDef {
  std::string id;
  std::string name;
  std::string nameZh;
  std::string group;
  float minVal = -1.0f;
  float defaultVal = 0.0f;
  float maxVal = 1.0f;
  bool repeat = false;
};

struct V2Keyform {
  std::vector<float> coords;        // 1..3 input coordinates
  float scalarValue = 0.0f;         // For scalar properties
  std::vector<float> vectorValue;   // For meshDelta / warpGrid (flat dx,dy pairs)
  std::string stringValue;          // For slotAttachment
};

struct V2ParamBinding {
  std::string id;
  int targetNodeIndex = -1;
  std::string targetNodeId;
  V2BindingProperty property = V2BindingProperty::TranslateX;
  V2CombineMode combine = V2CombineMode::Add;
  std::vector<int> inputParamIndices;
  std::vector<V2Keyform> keyforms;
  // Sorted unique grid axis values per input dimension (for fast 1D/2D/3D lookup)
  std::vector<std::vector<float>> axisValues;
};

struct V2PhysicsInput {
  int paramIndex = -1;
  float weight = 1.0f;
  int axis = 0;  // 0=x, 1=y, 2=angle
};

struct V2PhysicsPendulum {
  float length = 1.0f;
  float reaction = 1.0f;
  float damping = 5.0f;
  float stiffness = 40.0f;
  float scale = 1.0f;
  float angle = 0.0f;
  float velocity = 0.0f;
};

struct V2PhysicsOutput {
  int targetType = 0;  // 0=param, 1=node, 2=bone
  int targetIndex = -1;
  std::string targetId;
  V2BindingProperty property = V2BindingProperty::Rotation;
  float scale = 1.0f;
};

struct V2PhysicsChain {
  std::string id;
  std::string name;
  bool enabled = true;
  float prevInput = 0.0f;
  bool hasPrevInput = false;
  std::vector<V2PhysicsInput> inputs;
  std::vector<V2PhysicsPendulum> pendulums;
  std::vector<V2PhysicsOutput> outputs;
};

struct V2ExpressionParamOp {
  int paramIndex = -1;
  std::string paramId;
  float value = 0.0f;
  V2CombineMode blend = V2CombineMode::Override;
};

struct V2ExpressionVisOp {
  int nodeIndex = -1;
  std::string nodeId;
  bool visible = true;
  bool hasOpacity = false;
  float opacity = 1.0f;
};

struct V2ExpressionDef {
  std::string id;
  std::string name;
  std::string nameZh;
  float fadeInSec = 0.25f;
  float fadeOutSec = 0.25f;
  std::string exclusiveGroup;
  std::vector<V2ExpressionParamOp> params;
  std::vector<V2ExpressionVisOp> nodeVisibility;
};

struct V2TrackingMapping {
  std::string source;
  int targetParamIndex = -1;
  float inMin = 0.0f;
  float inMax = 1.0f;
  float outMin = 0.0f;
  float outMax = 1.0f;
  float smoothing = 0.15f;
  float deadzone = 0.0f;
  bool invert = false;
};

struct V2EvaluatedPartState {
  V2Affine2D worldTransform;
  float opacity = 1.0f;
  float zIndexOffset = 0.0f;
  bool visible = true;
  std::vector<float> meshDeltaXY;  // optional per-vertex (dx, dy) in local space
  // Active ancestor warp deformers applied in parent->child order
  struct ActiveWarp {
    int cols = 0;
    int rows = 0;
    PartRect bounds;
    const std::vector<float>* gridDeltaXY = nullptr;
  };
  std::vector<ActiveWarp> ancestorWarps;
};

// Pure data-driven LangRig v2 package loader & deterministic graph evaluator.
class RigGraphRuntime {
 public:
  RigGraphRuntime() = default;

  void Clear();

  // Loads a LangRig v2 package (`.l2rig` ZIP or unpacked directory) from `pkgFs`.
  // Also populates `outManifest` so textures, PSD caching, skeleton, expressions,
  // and optional v1 procedural compatibility integrate seamlessly with LangRigEngine.
  bool LoadFromPackage(
      const PackageFs& pkgFs,
      RigManifest& outManifest,
      nlohmann::json& outRawSummaryJson,
      bool& outUseLegacyProceduralCompat,
      std::string* outError = nullptr);

  bool IsLoaded() const { return loaded_; }
  bool IsPureDataDriven() const { return loaded_ && !legacyProceduralCompat_; }

  // Binds loaded MeshPart nodes to LangRigEngine's sorted parts array by ID.
  void BindEnginePartIndices(const std::unordered_map<std::string, size_t>& partIndexById);

  // Resets generic v2 physics chain states.
  void ResetPhysics();

  // Applies deterministic 10-stage LangRig v2 parameter mixing, generic 480Hz physics,
  // node transform hierarchy, warp deformers, and mesh keyforms for one frame.
  void EvaluateFrame(
      float dt,
      const ParamValues& baseParams,
      const std::unordered_map<std::string, float>& extraParams,
      const std::vector<std::string>& activeExpressionIds,
      bool physicsEnabled,
      std::vector<V2EvaluatedPartState>& outPartStates,
      size_t enginePartCount);

  // Deforms a single MeshPart's base vertices using its evaluated V2EvaluatedPartState.
  static void DeformVerticesFromState(
      const V2EvaluatedPartState& state,
      const std::vector<float>& baseXY,
      std::vector<float>& outXY);

  // Evaluates a single 1D/2D/3D binding given current parameter vector (exposed for unit tests).
  float EvaluateScalarBinding(const V2ParamBinding& b, const std::vector<float>& paramVals) const;
  void EvaluateVectorBinding(
      const V2ParamBinding& b,
      const std::vector<float>& paramVals,
      std::vector<float>& outVec) const;

  const std::vector<V2GraphNode>& Nodes() const { return nodes_; }
  const std::vector<V2ParamDef>& Parameters() const { return params_; }
  const std::vector<V2ParamBinding>& Bindings() const { return bindings_; }
  const std::vector<V2PhysicsChain>& PhysicsChains() const { return physicsChains_; }
  const std::vector<V2ExpressionDef>& Expressions() const { return expressions_; }

 private:
  bool loaded_ = false;
  bool legacyProceduralCompat_ = false;
  int physicsSubstepHz_ = 480;
  float softOutKnee_ = 0.70f;
  float softOutLimit_ = 1.25f;

  std::vector<V2GraphNode> nodes_;
  std::unordered_map<std::string, int> nodeIndexById_;
  std::vector<int> topoOrder_;

  std::vector<V2ParamDef> params_;
  std::unordered_map<std::string, int> paramIndexById_;

  std::vector<V2ParamBinding> bindings_;
  std::vector<V2PhysicsChain> physicsChains_;
  std::vector<V2ExpressionDef> expressions_;
  std::unordered_map<std::string, int> exprIndexById_;
  std::vector<V2TrackingMapping> trackingMappings_;

  // Scratch buffers reused per frame (zero steady-state heap allocations)
  std::vector<float> curParams_;
  std::vector<V2Transform2D> nodeLocalTransforms_;
  std::vector<V2Affine2D> nodeWorldTransforms_;
  std::vector<float> nodeWorldOpacity_;
  std::vector<float> nodeZOffsets_;
  std::vector<uint8_t> nodeWorldVisible_;
  std::vector<std::vector<float>> warpNodeDeltas_;
  std::vector<std::vector<float>> meshNodeDeltas_;
};

}  // namespace langrig
