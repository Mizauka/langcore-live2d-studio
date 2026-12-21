#pragma once

// Standalone Pure C++20 Live2D .moc3 (v1..v6 / Cubism 3.0..5.3) Binary Parser & Evaluator.
// Zero proprietary Cubism SDK headers, libs, or DLLs required.
// Wire layout derived from open MIT-licensed moc3 format specification.

#include <cstdint>
#include <string>
#include <vector>

namespace moc3_native {

struct Vec2 {
  float X = 0.0f;
  float Y = 0.0f;
};

struct Vec4 {
  float X = 1.0f;
  float Y = 1.0f;
  float Z = 1.0f;
  float W = 1.0f;
};

// Constant flags matching Cubism drawable_flag bit layout
constexpr uint8_t kFlagBlendAdditive = 1 << 0;
constexpr uint8_t kFlagBlendMultiplicative = 1 << 1;
constexpr uint8_t kFlagIsDoubleSided = 1 << 2;
constexpr uint8_t kFlagIsInvertedMask = 1 << 3;

// Dynamic flags
constexpr uint8_t kDynIsVisible = 1 << 0;

class NativeMoc3Model {
 public:
  bool LoadFromMemory(const uint8_t* data, size_t size, std::string& err);

  void ResetDynamicFlags();
  void Update();

  uint32_t GetMocVersion() const { return mocVersion_; }

  void ReadCanvasInfo(Vec2& outSize, Vec2& outOrigin, float& outPpu) const {
    outSize = {canvasWidth_, canvasHeight_};
    outOrigin = {canvasOriginX_, canvasOriginY_};
    outPpu = pixelsPerUnit_;
  }

  // Parameters
  int GetParameterCount() const { return static_cast<int>(params_.size()); }
  const char* GetParameterId(int i) const { return params_[static_cast<size_t>(i)].id.c_str(); }
  float GetParameterMin(int i) const { return params_[static_cast<size_t>(i)].minVal; }
  float GetParameterMax(int i) const { return params_[static_cast<size_t>(i)].maxVal; }
  float GetParameterDefault(int i) const { return params_[static_cast<size_t>(i)].defaultVal; }
  float* GetParameterValues() { return paramValues_.data(); }

  // Parts
  int GetPartCount() const { return static_cast<int>(parts_.size()); }
  const char* GetPartId(int i) const { return parts_[static_cast<size_t>(i)].id.c_str(); }
  int GetPartParentIndex(int i) const { return parts_[static_cast<size_t>(i)].parentPartIdx; }
  float* GetPartOpacities() { return partOpacities_.data(); }

  // Drawables (ArtMeshes)
  int GetDrawableCount() const { return static_cast<int>(meshes_.size()); }
  const char* GetDrawableId(int i) const { return meshes_[static_cast<size_t>(i)].id.c_str(); }
  uint8_t GetDrawableConstantFlag(int i) const { return meshes_[static_cast<size_t>(i)].drawableFlag; }
  uint8_t GetDrawableDynamicFlag(int i) const { return meshDynamicFlags_[static_cast<size_t>(i)]; }
  int GetDrawableTextureIndex(int i) const { return meshes_[static_cast<size_t>(i)].textureNo; }
  int GetDrawableDrawOrder(int i) const { return meshDrawOrders_[static_cast<size_t>(i)]; }
  int GetDrawableRenderOrder(int i) const { return meshRenderOrders_[static_cast<size_t>(i)]; }
  float GetDrawableOpacity(int i) const { return meshOpacities_[static_cast<size_t>(i)]; }
  int GetDrawableParentPartIndex(int i) const { return meshes_[static_cast<size_t>(i)].parentPartIdx; }
  int GetDrawableBlendMode(int i) const { return meshes_[static_cast<size_t>(i)].blendMode; }
  Vec4 GetDrawableMultiplyColor(int i) const { return meshMulColors_[static_cast<size_t>(i)]; }
  Vec4 GetDrawableScreenColor(int i) const { return meshScrColors_[static_cast<size_t>(i)]; }
  int GetDrawableMaskCount(int i) const { return static_cast<int>(meshes_[static_cast<size_t>(i)].masks.size()); }
  const int* GetDrawableMasks(int i) const {
    const auto& m = meshes_[static_cast<size_t>(i)].masks;
    return m.empty() ? nullptr : m.data();
  }
  int GetDrawableVertexCount(int i) const { return meshes_[static_cast<size_t>(i)].vertexCount; }
  const Vec2* GetDrawableVertexPositions(int i) const {
    const auto& p = meshWorldPositions_[static_cast<size_t>(i)];
    return p.empty() ? nullptr : p.data();
  }
  const Vec2* GetDrawableVertexUvs(int i) const {
    const auto& u = meshes_[static_cast<size_t>(i)].uvs;
    return u.empty() ? nullptr : u.data();
  }
  int GetDrawableIndexCount(int i) const { return static_cast<int>(meshes_[static_cast<size_t>(i)].indices.size()); }
  const uint16_t* GetDrawableIndices(int i) const {
    const auto& idx = meshes_[static_cast<size_t>(i)].indices;
    return idx.empty() ? nullptr : idx.data();
  }

 private:
  struct ParamDef {
    std::string id;
    float minVal = 0.0f;
    float maxVal = 1.0f;
    float defaultVal = 0.0f;
    bool repeat = false;
    int type = 0;  // 0 = Normal, 1 = BlendShape
  };

  struct KeyTableDef {
    int ownerParamIdx = -1;
    std::vector<float> keys;
  };

  struct BindingDef {
    std::vector<int> keyTableIndices;
  };

  struct BlendKeyTableDef {
    int ownerParamIdx = -1;
    int baseKeyIdx = 0;
    std::vector<float> keys;
  };

  struct BlendConstraintDef {
    int paramIdx = -1;
    std::vector<float> keys;
    std::vector<float> weights;
  };

  struct BlendBindingDef {
    int keyTableIdx = -1;
    int keyBsOff = 0;
    int keyBsLen = 0;
    std::vector<int> constraintIndices;
  };

  struct ColorRgb {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
  };

  struct PartDef {
    std::string id;
    int bindingIdx = -1;
    int keyformOff = 0;
    int keyLen = 0;
    bool visible = true;
    bool enable = true;
    int parentPartIdx = -1;
    std::vector<int> bsBindingIndices;
  };

  struct WarpKeyform {
    float opacity = 1.0f;
    int posOff = 0;  // float index into keyPosXY_
    ColorRgb mul{1.0f, 1.0f, 1.0f};
    ColorRgb scr{0.0f, 0.0f, 0.0f};
    bool hasBsMul = false;
    bool hasBsScr = false;
  };

  struct WarpDef {
    int deformerIdx = -1;
    int bindingIdx = -1;
    int keyformOff = 0;
    int keyLen = 0;
    int vertexCount = 0;
    int rows = 1;
    int cols = 1;
    bool quadTransform = true;
    std::vector<int> bsBindingIndices;
  };

  struct RotationKeyform {
    float opacity = 1.0f;
    float angle = 0.0f;
    float originX = 0.0f;
    float originY = 0.0f;
    float scale = 1.0f;
    bool reflectX = false;
    bool reflectY = false;
    ColorRgb mul{1.0f, 1.0f, 1.0f};
    ColorRgb scr{0.0f, 0.0f, 0.0f};
    bool hasBsMul = false;
    bool hasBsScr = false;
  };

  struct RotationDef {
    int deformerIdx = -1;
    int bindingIdx = -1;
    int keyformOff = 0;
    int keyLen = 0;
    float baseAngle = 0.0f;
    std::vector<int> bsBindingIndices;
  };

  struct DeformerDef {
    std::string id;
    int bindingIdx = -1;
    bool visible = true;
    bool enable = true;
    int parentPartIdx = -1;
    int parentDeformerIdx = -1;
    int type = 0;  // 0 = Warp, 1 = Rotation
    int localIdx = 0;
  };

  struct ArtMeshKeyform {
    float opacity = 1.0f;
    float drawOrder = 0.0f;
    int posOff = 0;  // float index into keyPosXY_
    ColorRgb mul{1.0f, 1.0f, 1.0f};
    ColorRgb scr{0.0f, 0.0f, 0.0f};
    bool hasBsMul = false;
    bool hasBsScr = false;
  };

  struct ArtMeshDef {
    std::string id;
    int bindingIdx = -1;
    int keyformOff = 0;
    int keyLen = 0;
    bool visible = true;
    bool enable = true;
    int parentPartIdx = -1;
    int parentDeformerIdx = -1;
    int textureNo = 0;
    uint8_t drawableFlag = 0;
    int blendMode = -1;
    int vertexCount = 0;
    std::vector<Vec2> uvs;
    std::vector<uint16_t> indices;
    std::vector<int> masks;
    std::vector<int> bsBindingIndices;
  };

  struct GluePair {
    uint16_t posA = 0;
    float weightA = 0.5f;
    uint16_t posB = 0;
    float weightB = 0.5f;
  };

  struct GlueDef {
    int bindingIdx = -1;
    int keyformOff = 0;
    int keyLen = 0;
    int meshIdxA = -1;
    int meshIdxB = -1;
    std::vector<GluePair> pairs;
    std::vector<int> bsBindingIndices;
  };

  struct ActiveKeyWeight {
    int comboIdx = 0;
    float weight = 1.0f;
  };

  struct EvalWarpState {
    std::vector<Vec2> points;
    float localOpacity = 1.0f;
    ColorRgb localMul{1.0f, 1.0f, 1.0f};
    ColorRgb localScr{0.0f, 0.0f, 0.0f};
  };

  struct EvalRotationState {
    // World-space similarity transform (transforms Rotation's pixel-sized local points directly to world model-units!)
    Vec2 worldOrigin{0.0f, 0.0f};
    float worldAngleDeg = 0.0f;
    float worldScale = 1.0f;  // includes 1/ppu from outermost rotation on branch
    bool worldReflectX = false;
    bool worldReflectY = false;
    float localOpacity = 1.0f;
    ColorRgb localMul{1.0f, 1.0f, 1.0f};
    ColorRgb localScr{0.0f, 0.0f, 0.0f};
  };

  void EvalBindingWeights(int bindingIdx, std::vector<ActiveKeyWeight>& out) const;
  float EvalBlendConstraint(int constraintIdx) const;
  void EvalBlendBindingWeights(int bsBindingIdx, std::vector<ActiveKeyWeight>& out) const;
  float NormalizedParamValue(int paramIdx) const;

  Vec2 EvalWarpWorld(int warpLocalIdx, Vec2 uv) const;
  Vec2 EvalRotationWorld(int rotLocalIdx, Vec2 pt) const;
  Vec2 TransformPointByDirectParent(int parentDeformerIdx, Vec2 pt) const;
  int FindNearestRotationAncestor(int deformerIdx) const;

  uint32_t mocVersion_ = 0;
  float pixelsPerUnit_ = 1.0f;
  float canvasOriginX_ = 0.0f;
  float canvasOriginY_ = 0.0f;
  float canvasWidth_ = 0.0f;
  float canvasHeight_ = 0.0f;
  uint8_t canvasFlag_ = 0;

  std::vector<ParamDef> params_;
  std::vector<KeyTableDef> keyTables_;
  std::vector<BindingDef> bindings_;
  std::vector<BlendKeyTableDef> blendKeyTables_;
  std::vector<BlendConstraintDef> blendConstraints_;
  std::vector<BlendBindingDef> blendBindings_;

  std::vector<PartDef> parts_;
  std::vector<int> partTopoOrder_;
  std::vector<float> partKeyDrawOrders_;

  std::vector<DeformerDef> deformers_;
  std::vector<int> deformerTopoOrder_;
  std::vector<WarpDef> warps_;
  std::vector<WarpKeyform> warpKeyforms_;
  std::vector<RotationDef> rotations_;
  std::vector<RotationKeyform> rotationKeyforms_;

  std::vector<ArtMeshDef> meshes_;
  std::vector<ArtMeshKeyform> meshKeyforms_;
  std::vector<int> meshTieBreakRank_;
  std::vector<float> keyPosXY_;

  std::vector<GlueDef> glues_;
  std::vector<float> glueKeyIntensities_;

  // Mutable runtime state
  std::vector<float> paramValues_;
  std::vector<float> partOpacities_;
  std::vector<float> partEffectiveOpacities_;

  std::vector<EvalWarpState> evalWarps_;
  std::vector<EvalRotationState> evalRotations_;
  std::vector<float> deformerEffectiveOpacities_;
  std::vector<ColorRgb> deformerEffectiveMul_;
  std::vector<ColorRgb> deformerEffectiveScr_;

  std::vector<std::vector<Vec2>> meshWorldPositions_;
  std::vector<float> meshOpacities_;
  std::vector<int> meshDrawOrders_;
  std::vector<int> meshRenderOrders_;
  std::vector<uint8_t> meshDynamicFlags_;
  std::vector<Vec4> meshMulColors_;
  std::vector<Vec4> meshScrColors_;
};

}  // namespace moc3_native
