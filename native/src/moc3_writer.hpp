#pragma once

// Pure C++20 Live2D .moc3 (Version 3 / Cubism 3.3+) Binary Serializer.
// Zero proprietary Cubism SDK headers, libs, or DLLs required.
// Produces spec-compliant 64-byte aligned .moc3 v3 binaries loadable by
// VTube Studio, Cubism Core 3.x/4.x/5.x, and our own NativeMoc3Model.

#include <cstdint>
#include <string>
#include <vector>

#include "moc3_native_parser.hpp"

namespace moc3_native {

struct Moc3WarpKeyformSpec {
  float opacity = 1.0f;
  // Row-major (rows+1)*(cols+1) points in parent space (or world space if root deformer)
  std::vector<Vec2> points;
};

struct Moc3RotationKeyformSpec {
  float opacity = 1.0f;
  float angle = 0.0f;
  float originX = 0.0f;
  float originY = 0.0f;
  float scale = 1.0f;
  bool reflectX = false;
  bool reflectY = false;
};

struct Moc3ArtMeshKeyformSpec {
  float opacity = 1.0f;
  float drawOrder = 500.0f;
  // Vertex positions in direct parent deformer's local space (normalized [0..1] if parent is WarpDeformer,
  // or Cubism world coordinates if parentDeformerIdx == -1)
  std::vector<Vec2> positions;
};

class Moc3Builder {
 public:
  Moc3Builder();

  void SetCanvas(float width, float height, float originX, float originY, float pixelsPerUnit);

  int AddPart(const std::string& id, int parentPartIdx = -1, bool visible = true);
  int AddParameter(
      const std::string& id,
      float minVal,
      float maxVal,
      float defaultVal,
      bool repeat = false);

  // Creates or reuses an identical key table owned by paramIdx (keys must be sorted ascending).
  int AddKeyTable(int paramIdx, const std::vector<float>& keys);

  // Creates or reuses a binding over the given key table indices (empty -> binding 0).
  int AddBinding(const std::vector<int>& keyTableIndices);

  // Returns global deformerIdx (to pass as parentDeformerIdx to child deformers / ArtMeshes).
  int AddWarpDeformer(
      const std::string& id,
      int parentPartIdx,
      int parentDeformerIdx,
      int bindingIdx,
      int rows,
      int cols,
      const std::vector<Moc3WarpKeyformSpec>& keyforms,
      bool quadTransform = true);

  int AddRotationDeformer(
      const std::string& id,
      int parentPartIdx,
      int parentDeformerIdx,
      int bindingIdx,
      float baseAngle,
      const std::vector<Moc3RotationKeyformSpec>& keyforms);

  // uvsTopDown uses standard top-down PNG UV coordinates (v=0 at top, v=1 at bottom; canvasFlag=0).
  int AddArtMesh(
      const std::string& id,
      int parentPartIdx,
      int parentDeformerIdx,
      int textureNo,
      uint8_t drawableFlag,
      const std::vector<Vec2>& uvsTopDown,
      const std::vector<uint16_t>& indices,
      const std::vector<int>& maskMeshIndices,
      int bindingIdx,
      const std::vector<Moc3ArtMeshKeyformSpec>& keyforms);

  void SetArtMeshMasks(int meshIdx, const std::vector<int>& maskMeshIndices);

  bool Build(std::vector<uint8_t>& outBytes, std::string& outError) const;

 private:
  struct PartSpec {
    std::string id;
    int parentPartIdx = -1;
    bool visible = true;
  };

  struct ParamSpec {
    std::string id;
    float minVal = 0.0f;
    float maxVal = 1.0f;
    float defaultVal = 0.0f;
    bool repeat = false;
  };

  struct KeyTableSpec {
    int paramIdx = 0;
    std::vector<float> keys;
  };

  struct BindingSpec {
    std::vector<int> keyTableIds;  // logical indices into keyTables_
  };

  struct DeformerSpec {
    std::string id;
    int bindingIdx = 0;
    int parentPartIdx = 0;
    int parentDeformerIdx = -1;
    int type = 0;  // 0 = Warp, 1 = Rotation
    int localIdx = 0;
  };

  struct WarpSpec {
    int bindingIdx = 0;
    int rows = 1;
    int cols = 1;
    bool quadTransform = true;
    std::vector<Moc3WarpKeyformSpec> keyforms;
  };

  struct RotationSpec {
    int bindingIdx = 0;
    float baseAngle = 0.0f;
    std::vector<Moc3RotationKeyformSpec> keyforms;
  };

  struct MeshSpec {
    std::string id;
    int parentPartIdx = 0;
    int parentDeformerIdx = -1;
    int textureNo = 0;
    uint8_t drawableFlag = kFlagIsDoubleSided;
    int bindingIdx = 0;
    std::vector<Vec2> uvsTopDown;
    std::vector<uint16_t> indices;
    std::vector<int> masks;
    std::vector<Moc3ArtMeshKeyformSpec> keyforms;
  };

  float canvasWidth_ = 1000.0f;
  float canvasHeight_ = 1000.0f;
  float canvasOriginX_ = 500.0f;
  float canvasOriginY_ = 500.0f;
  float pixelsPerUnit_ = 1000.0f;

  std::vector<PartSpec> parts_;
  std::vector<ParamSpec> params_;
  std::vector<KeyTableSpec> keyTables_;
  std::vector<BindingSpec> bindings_;
  std::vector<DeformerSpec> deformers_;
  std::vector<WarpSpec> warps_;
  std::vector<RotationSpec> rotations_;
  std::vector<MeshSpec> meshes_;
};

}  // namespace moc3_native
