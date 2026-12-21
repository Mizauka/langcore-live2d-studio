#include "moc3_writer.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace moc3_native {

namespace {

constexpr size_t kAlign = 64;
constexpr size_t kSectionTableOffset = 64;
constexpr size_t kSectionCountV3 = 160;
constexpr size_t kFirstSectionOffset = 1984;  // Matches Cubism 3.3+ 64-bit in-place revival space

size_t AlignUp(size_t v, size_t a) {
  return (v + a - 1) & ~(a - 1);
}

struct BinWriter {
  std::vector<uint8_t> buf;
  uint32_t sectionOffsets[kSectionCountV3] = {};

  void BeginHeader() {
    buf.assign(kFirstSectionOffset, 0);
    buf[0] = 'M';
    buf[1] = 'O';
    buf[2] = 'C';
    buf[3] = '3';
    buf[4] = 3;  // Version 3 (universal Cubism 3.3 / 4.x / 5.x / VTube Studio)
    buf[5] = 0;  // Little-endian
  }

  void PadTo64() {
    const size_t next = AlignUp(buf.size(), kAlign);
    if (next > buf.size()) buf.resize(next, 0);
  }

  void StartSection(size_t secIdx) {
    PadTo64();
    sectionOffsets[secIdx] = static_cast<uint32_t>(buf.size());
  }

  void EndSection(size_t secIdx) {
    // Ensure every section occupies at least 64 bytes so offsets strictly advance
    const size_t start = sectionOffsets[secIdx];
    const size_t minEnd = start + kAlign;
    if (buf.size() < minEnd) buf.resize(minEnd, 0);
    PadTo64();
  }

  void WriteZeros(size_t nBytes) {
    if (nBytes > 0) buf.resize(buf.size() + nBytes, 0);
  }

  void WriteU8(uint8_t v) { buf.push_back(v); }

  void WriteU16(uint16_t v) {
    const size_t off = buf.size();
    buf.resize(off + 2);
    std::memcpy(buf.data() + off, &v, 2);
  }

  void WriteI32(int32_t v) {
    const size_t off = buf.size();
    buf.resize(off + 4);
    std::memcpy(buf.data() + off, &v, 4);
  }

  void WriteF32(float v) {
    if (!std::isfinite(v)) v = 0.0f;
    const size_t off = buf.size();
    buf.resize(off + 4);
    std::memcpy(buf.data() + off, &v, 4);
  }

  void WriteFixedStr64(const std::string& s) {
    const size_t off = buf.size();
    buf.resize(off + 64, 0);
    const size_t n = std::min<size_t>(s.size(), 63);
    if (n > 0) std::memcpy(buf.data() + off, s.data(), n);
  }

  void FinalizeOffsetTable() {
    for (size_t i = 0; i < kSectionCountV3; ++i) {
      const uint32_t v = sectionOffsets[i];
      std::memcpy(buf.data() + kSectionTableOffset + i * 4, &v, 4);
    }
  }
};

}  // namespace

Moc3Builder::Moc3Builder() {
  // Binding 0 is always the canonical empty binding (keyTableLen = 0 -> 1 static keyform)
  bindings_.push_back(BindingSpec{});
}

void Moc3Builder::SetCanvas(
    float width,
    float height,
    float originX,
    float originY,
    float pixelsPerUnit) {
  canvasWidth_ = std::max(1.0f, width);
  canvasHeight_ = std::max(1.0f, height);
  canvasOriginX_ = originX;
  canvasOriginY_ = originY;
  pixelsPerUnit_ = std::max(1.0f, pixelsPerUnit);
}

int Moc3Builder::AddPart(const std::string& id, int parentPartIdx, bool visible) {
  PartSpec ps;
  ps.id = id.empty() ? ("Part" + std::to_string(parts_.size())) : id;
  ps.parentPartIdx = parentPartIdx;
  ps.visible = visible;
  const int idx = static_cast<int>(parts_.size());
  parts_.push_back(std::move(ps));
  return idx;
}

int Moc3Builder::AddParameter(
    const std::string& id,
    float minVal,
    float maxVal,
    float defaultVal,
    bool repeat) {
  for (size_t i = 0; i < params_.size(); ++i) {
    if (params_[i].id == id) return static_cast<int>(i);
  }
  ParamSpec p;
  p.id = id.empty() ? ("Param" + std::to_string(params_.size())) : id;
  p.minVal = minVal;
  p.maxVal = std::max(minVal + 1e-4f, maxVal);
  p.defaultVal = std::clamp(defaultVal, p.minVal, p.maxVal);
  p.repeat = repeat;
  const int idx = static_cast<int>(params_.size());
  params_.push_back(std::move(p));
  return idx;
}

int Moc3Builder::AddKeyTable(int paramIdx, const std::vector<float>& keys) {
  if (paramIdx < 0 || paramIdx >= static_cast<int>(params_.size()) || keys.empty()) {
    return -1;
  }
  std::vector<float> sorted = keys;
  std::sort(sorted.begin(), sorted.end());

  // Deduplicate identical (paramIdx, keys)
  for (size_t i = 0; i < keyTables_.size(); ++i) {
    if (keyTables_[i].paramIdx != paramIdx) continue;
    if (keyTables_[i].keys.size() != sorted.size()) continue;
    bool same = true;
    for (size_t k = 0; k < sorted.size(); ++k) {
      if (std::fabs(keyTables_[i].keys[k] - sorted[k]) > 1e-5f) {
        same = false;
        break;
      }
    }
    if (same) return static_cast<int>(i);
  }

  const int idx = static_cast<int>(keyTables_.size());
  keyTables_.push_back(KeyTableSpec{paramIdx, std::move(sorted)});
  return idx;
}

int Moc3Builder::AddBinding(const std::vector<int>& keyTableIndices) {
  if (keyTableIndices.empty()) return 0;
  for (size_t i = 1; i < bindings_.size(); ++i) {
    if (bindings_[i].keyTableIds == keyTableIndices) {
      return static_cast<int>(i);
    }
  }
  const int idx = static_cast<int>(bindings_.size());
  bindings_.push_back(BindingSpec{keyTableIndices});
  return idx;
}

int Moc3Builder::AddWarpDeformer(
    const std::string& id,
    int parentPartIdx,
    int parentDeformerIdx,
    int bindingIdx,
    int rows,
    int cols,
    const std::vector<Moc3WarpKeyformSpec>& keyforms,
    bool quadTransform) {
  const int localIdx = static_cast<int>(warps_.size());
  const int defIdx = static_cast<int>(deformers_.size());

  WarpSpec ws;
  ws.bindingIdx = std::clamp(bindingIdx, 0, static_cast<int>(bindings_.size()) - 1);
  ws.rows = std::max(1, rows);
  ws.cols = std::max(1, cols);
  ws.quadTransform = quadTransform;
  ws.keyforms = keyforms;
  warps_.push_back(std::move(ws));

  DeformerSpec ds;
  ds.id = id.empty() ? ("D_Warp_" + std::to_string(defIdx)) : id;
  ds.bindingIdx = warps_.back().bindingIdx;
  ds.parentPartIdx = std::max(0, parentPartIdx);
  ds.parentDeformerIdx = parentDeformerIdx;
  ds.type = 0;
  ds.localIdx = localIdx;
  deformers_.push_back(std::move(ds));

  return defIdx;
}

int Moc3Builder::AddRotationDeformer(
    const std::string& id,
    int parentPartIdx,
    int parentDeformerIdx,
    int bindingIdx,
    float baseAngle,
    const std::vector<Moc3RotationKeyformSpec>& keyforms) {
  const int localIdx = static_cast<int>(rotations_.size());
  const int defIdx = static_cast<int>(deformers_.size());

  RotationSpec rs;
  rs.bindingIdx = std::clamp(bindingIdx, 0, static_cast<int>(bindings_.size()) - 1);
  rs.baseAngle = baseAngle;
  rs.keyforms = keyforms;
  rotations_.push_back(std::move(rs));

  DeformerSpec ds;
  ds.id = id.empty() ? ("D_Rot_" + std::to_string(defIdx)) : id;
  ds.bindingIdx = rotations_.back().bindingIdx;
  ds.parentPartIdx = std::max(0, parentPartIdx);
  ds.parentDeformerIdx = parentDeformerIdx;
  ds.type = 1;
  ds.localIdx = localIdx;
  deformers_.push_back(std::move(ds));

  return defIdx;
}

int Moc3Builder::AddArtMesh(
    const std::string& id,
    int parentPartIdx,
    int parentDeformerIdx,
    int textureNo,
    uint8_t drawableFlag,
    const std::vector<Vec2>& uvsTopDown,
    const std::vector<uint16_t>& indices,
    const std::vector<int>& maskMeshIndices,
    int bindingIdx,
    const std::vector<Moc3ArtMeshKeyformSpec>& keyforms) {
  MeshSpec ms;
  ms.id = id.empty() ? ("ArtMesh_" + std::to_string(meshes_.size())) : id;
  ms.parentPartIdx = std::max(0, parentPartIdx);
  ms.parentDeformerIdx = parentDeformerIdx;
  ms.textureNo = std::max(0, textureNo);
  ms.drawableFlag = drawableFlag;
  ms.bindingIdx = std::clamp(bindingIdx, 0, static_cast<int>(bindings_.size()) - 1);
  ms.uvsTopDown = uvsTopDown;
  ms.indices = indices;
  ms.masks = maskMeshIndices;
  ms.keyforms = keyforms;
  const int idx = static_cast<int>(meshes_.size());
  meshes_.push_back(std::move(ms));
  return idx;
}

void Moc3Builder::SetArtMeshMasks(int meshIdx, const std::vector<int>& maskMeshIndices) {
  if (meshIdx >= 0 && meshIdx < static_cast<int>(meshes_.size())) {
    meshes_[static_cast<size_t>(meshIdx)].masks = maskMeshIndices;
  }
}

bool Moc3Builder::Build(std::vector<uint8_t>& outBytes, std::string& outError) const {
  if (parts_.empty()) {
    outError = "MOC3 requires at least 1 Part.";
    return false;
  }
  if (meshes_.empty()) {
    outError = "MOC3 requires at least 1 ArtMesh.";
    return false;
  }

  // 1. Group keyTables contiguously by owner paramIdx (required by .moc3 param.keyTableOff/Len!)
  const int nParams = static_cast<int>(params_.size());
  std::vector<int> paramKtOff(static_cast<size_t>(nParams), 0);
  std::vector<int> paramKtLen(static_cast<size_t>(nParams), 0);
  std::vector<int> oldKtToNew(keyTables_.size(), -1);
  std::vector<KeyTableSpec> orderedKts;
  orderedKts.reserve(keyTables_.size());

  for (int p = 0; p < nParams; ++p) {
    paramKtOff[static_cast<size_t>(p)] = static_cast<int>(orderedKts.size());
    for (size_t kt = 0; kt < keyTables_.size(); ++kt) {
      if (keyTables_[kt].paramIdx == p) {
        oldKtToNew[kt] = static_cast<int>(orderedKts.size());
        orderedKts.push_back(keyTables_[kt]);
      }
    }
    // Cubism Core expects every parameter to own >= 1 key table covering [minVal, maxVal]
    if (static_cast<int>(orderedKts.size()) == paramKtOff[static_cast<size_t>(p)]) {
      orderedKts.push_back(KeyTableSpec{p, {params_[static_cast<size_t>(p)].minVal, params_[static_cast<size_t>(p)].maxVal}});
    }
    paramKtLen[static_cast<size_t>(p)] =
        static_cast<int>(orderedKts.size()) - paramKtOff[static_cast<size_t>(p)];
  }

  // Flatten keys & keyTable indices for bindings
  std::vector<int32_t> ktKeysOff(orderedKts.size(), 0);
  std::vector<int32_t> ktKeysLen(orderedKts.size(), 0);
  std::vector<float> flatKeys;
  for (size_t i = 0; i < orderedKts.size(); ++i) {
    ktKeysOff[i] = static_cast<int32_t>(flatKeys.size());
    ktKeysLen[i] = static_cast<int32_t>(orderedKts[i].keys.size());
    for (float k : orderedKts[i].keys) flatKeys.push_back(k);
  }

  std::vector<int32_t> bindKtOff(bindings_.size(), 0);
  std::vector<int32_t> bindKtLen(bindings_.size(), 0);
  std::vector<int32_t> flatBindKtIdx;
  for (size_t b = 0; b < bindings_.size(); ++b) {
    bindKtOff[b] = static_cast<int32_t>(flatBindKtIdx.size());
    for (int oldId : bindings_[b].keyTableIds) {
      if (oldId >= 0 && static_cast<size_t>(oldId) < oldKtToNew.size() && oldKtToNew[static_cast<size_t>(oldId)] >= 0) {
        flatBindKtIdx.push_back(oldKtToNew[static_cast<size_t>(oldId)]);
      }
    }
    bindKtLen[b] = static_cast<int32_t>(flatBindKtIdx.size()) - bindKtOff[b];
  }

  auto expectedKeyLenForBinding = [&](int bIdx) -> int {
    int total = 1;
    const int off = bindKtOff[static_cast<size_t>(bIdx)];
    const int len = bindKtLen[static_cast<size_t>(bIdx)];
    for (int i = 0; i < len; ++i) {
      const int kt = flatBindKtIdx[static_cast<size_t>(off + i)];
      total *= std::max(1, ktKeysLen[static_cast<size_t>(kt)]);
    }
    return total;
  };

  // 2. Flatten Warp, Rotation, and ArtMesh keyforms + position/UV/index/mask pools
  std::vector<float> keyPosXY;
  std::vector<float> warpKfOpacity;
  std::vector<int32_t> warpKfPosOff;
  std::vector<int32_t> warpKfOff(warps_.size(), 0);
  std::vector<int32_t> warpKfLen(warps_.size(), 0);
  std::vector<int32_t> warpVertCount(warps_.size(), 0);

  for (size_t i = 0; i < warps_.size(); ++i) {
    const auto& w = warps_[i];
    const int vCount = (w.rows + 1) * (w.cols + 1);
    const int expectK = expectedKeyLenForBinding(w.bindingIdx);
    if (static_cast<int>(w.keyforms.size()) != expectK) {
      outError = "WarpDeformer keyform count mismatch for warp " + std::to_string(i);
      return false;
    }
    warpKfOff[i] = static_cast<int32_t>(warpKfOpacity.size());
    warpKfLen[i] = expectK;
    warpVertCount[i] = vCount;
    for (const auto& kf : w.keyforms) {
      if (static_cast<int>(kf.points.size()) != vCount) {
        outError = "WarpDeformer keyform point count mismatch for warp " + std::to_string(i);
        return false;
      }
      warpKfOpacity.push_back(kf.opacity);
      warpKfPosOff.push_back(static_cast<int32_t>(keyPosXY.size()));
      for (const auto& pt : kf.points) {
        keyPosXY.push_back(pt.X);
        keyPosXY.push_back(pt.Y);
      }
    }
  }

  std::vector<float> rotKfOpacity, rotKfAngle, rotKfOriginX, rotKfOriginY, rotKfScale;
  std::vector<int32_t> rotKfReflectX, rotKfReflectY;
  std::vector<int32_t> rotKfOff(rotations_.size(), 0);
  std::vector<int32_t> rotKfLen(rotations_.size(), 0);

  for (size_t i = 0; i < rotations_.size(); ++i) {
    const auto& r = rotations_[i];
    const int expectK = expectedKeyLenForBinding(r.bindingIdx);
    if (static_cast<int>(r.keyforms.size()) != expectK) {
      outError = "RotationDeformer keyform count mismatch for rotation " + std::to_string(i);
      return false;
    }
    rotKfOff[i] = static_cast<int32_t>(rotKfOpacity.size());
    rotKfLen[i] = expectK;
    for (const auto& kf : r.keyforms) {
      rotKfOpacity.push_back(kf.opacity);
      rotKfAngle.push_back(kf.angle);
      rotKfOriginX.push_back(kf.originX);
      rotKfOriginY.push_back(kf.originY);
      rotKfScale.push_back(kf.scale);
      rotKfReflectX.push_back(kf.reflectX ? 1 : 0);
      rotKfReflectY.push_back(kf.reflectY ? 1 : 0);
    }
  }

  std::vector<float> meshKfOpacity, meshKfDrawOrder;
  std::vector<int32_t> meshKfPosOff;
  std::vector<int32_t> meshKfOff(meshes_.size(), 0);
  std::vector<int32_t> meshKfLen(meshes_.size(), 0);
  std::vector<int32_t> meshUvOff(meshes_.size(), 0);
  std::vector<int32_t> meshIdxOff(meshes_.size(), 0);
  std::vector<int32_t> meshIdxLen(meshes_.size(), 0);
  std::vector<int32_t> meshMaskOff(meshes_.size(), 0);
  std::vector<int32_t> meshMaskLen(meshes_.size(), 0);

  std::vector<float> flatUvs;
  std::vector<uint16_t> flatIndices;
  std::vector<int32_t> flatMasks;
  int32_t minDrawOrder = 1000;
  int32_t maxDrawOrder = 0;

  for (size_t m = 0; m < meshes_.size(); ++m) {
    const auto& am = meshes_[m];
    const int vCount = static_cast<int>(am.uvsTopDown.size());
    const int expectK = expectedKeyLenForBinding(am.bindingIdx);
    if (vCount <= 0 || am.indices.empty()) {
      outError = "ArtMesh " + am.id + " has empty geometry.";
      return false;
    }
    if (static_cast<int>(am.keyforms.size()) != expectK) {
      outError = "ArtMesh " + am.id + " keyform count mismatch (expected " +
                 std::to_string(expectK) + ", got " + std::to_string(am.keyforms.size()) + ").";
      return false;
    }

    meshKfOff[m] = static_cast<int32_t>(meshKfOpacity.size());
    meshKfLen[m] = expectK;
    for (const auto& kf : am.keyforms) {
      if (static_cast<int>(kf.positions.size()) != vCount) {
        outError = "ArtMesh " + am.id + " keyform vertex count mismatch.";
        return false;
      }
      meshKfOpacity.push_back(kf.opacity);
      meshKfDrawOrder.push_back(kf.drawOrder);
      const int32_t dInt = static_cast<int32_t>(std::lround(kf.drawOrder));
      if (dInt < minDrawOrder) minDrawOrder = dInt;
      if (dInt > maxDrawOrder) maxDrawOrder = dInt;
      meshKfPosOff.push_back(static_cast<int32_t>(keyPosXY.size()));
      for (const auto& p : kf.positions) {
        keyPosXY.push_back(p.X);
        keyPosXY.push_back(p.Y);
      }
    }

    meshUvOff[m] = static_cast<int32_t>(flatUvs.size());
    for (const auto& uv : am.uvsTopDown) {
      flatUvs.push_back(uv.X);
      flatUvs.push_back(uv.Y);
    }

    meshIdxOff[m] = static_cast<int32_t>(flatIndices.size());
    meshIdxLen[m] = static_cast<int32_t>(am.indices.size());
    for (uint16_t idx : am.indices) flatIndices.push_back(idx);

    if (am.masks.empty()) {
      meshMaskOff[m] = 0;
      meshMaskLen[m] = 0;
    } else {
      meshMaskOff[m] = static_cast<int32_t>(flatMasks.size());
      meshMaskLen[m] = static_cast<int32_t>(am.masks.size());
      for (int maskIdx : am.masks) flatMasks.push_back(maskIdx);
    }
  }

  if (maxDrawOrder < minDrawOrder) {
    minDrawOrder = 0;
    maxDrawOrder = 1000;
  }

  // 3. Serialize all 102 sections (0..101) with exact 64-byte alignment
  BinWriter w;
  w.BeginHeader();

  const int32_t nParts = static_cast<int32_t>(parts_.size());
  const int32_t nDeformers = static_cast<int32_t>(deformers_.size());
  const int32_t nWarps = static_cast<int32_t>(warps_.size());
  const int32_t nRotations = static_cast<int32_t>(rotations_.size());
  const int32_t nMeshes = static_cast<int32_t>(meshes_.size());

  // sec 0: CountInfo (32 int32s)
  w.StartSection(0);
  int32_t cnt[32] = {};
  cnt[0] = nParts;
  cnt[1] = nDeformers;
  cnt[2] = nWarps;
  cnt[3] = nRotations;
  cnt[4] = nMeshes;
  cnt[5] = nParams;
  cnt[6] = nParts;  // 1 PartKeyform per Part
  cnt[7] = static_cast<int32_t>(warpKfOpacity.size());
  cnt[8] = static_cast<int32_t>(rotKfOpacity.size());
  cnt[9] = static_cast<int32_t>(meshKfOpacity.size());
  cnt[10] = static_cast<int32_t>(keyPosXY.size());
  cnt[11] = static_cast<int32_t>(flatBindKtIdx.size());
  cnt[12] = static_cast<int32_t>(bindings_.size());
  cnt[13] = static_cast<int32_t>(orderedKts.size());
  cnt[14] = static_cast<int32_t>(flatKeys.size());
  cnt[15] = static_cast<int32_t>(flatUvs.size());
  cnt[16] = static_cast<int32_t>(flatIndices.size());
  cnt[17] = static_cast<int32_t>(flatMasks.size());
  cnt[18] = 1;        // 1 DrawOrderGroup
  cnt[19] = nMeshes;  // DrawOrderGroupObjects = all ArtMeshes
  cnt[20] = 0;        // Glues
  cnt[21] = 0;        // GlueInfo
  cnt[22] = 0;        // GlueKeyforms
  for (int i = 0; i < 32; ++i) w.WriteI32(cnt[i]);
  w.EndSection(0);

  // sec 1: CanvasInfo
  w.StartSection(1);
  w.WriteF32(pixelsPerUnit_);
  w.WriteF32(canvasOriginX_);
  w.WriteF32(canvasOriginY_);
  w.WriteF32(canvasWidth_);
  w.WriteF32(canvasHeight_);
  w.WriteU8(0);  // canvasFlag = 0 (standard top-down UVs in file)
  w.EndSection(1);

  // sec 2..9: Parts
  w.StartSection(2);
  w.WriteZeros(static_cast<size_t>(nParts) * 8);
  w.EndSection(2);

  w.StartSection(3);
  for (const auto& p : parts_) w.WriteFixedStr64(p.id);
  w.EndSection(3);

  w.StartSection(4);
  for (int i = 0; i < nParts; ++i) w.WriteI32(0);  // binding 0 (unbound)
  w.EndSection(4);

  w.StartSection(5);
  for (int i = 0; i < nParts; ++i) w.WriteI32(i);
  w.EndSection(5);

  w.StartSection(6);
  for (int i = 0; i < nParts; ++i) w.WriteI32(1);
  w.EndSection(6);

  w.StartSection(7);
  for (const auto& p : parts_) w.WriteI32(p.visible ? 1 : 0);
  w.EndSection(7);

  w.StartSection(8);
  for (int i = 0; i < nParts; ++i) w.WriteI32(1);
  w.EndSection(8);

  w.StartSection(9);
  for (const auto& p : parts_) w.WriteI32(p.parentPartIdx);
  w.EndSection(9);

  // sec 10..18: Deformers
  w.StartSection(10);
  w.WriteZeros(static_cast<size_t>(nDeformers) * 8);
  w.EndSection(10);

  w.StartSection(11);
  for (const auto& d : deformers_) w.WriteFixedStr64(d.id);
  w.EndSection(11);

  w.StartSection(12);
  for (const auto& d : deformers_) w.WriteI32(d.bindingIdx);
  w.EndSection(12);

  w.StartSection(13);
  for (int i = 0; i < nDeformers; ++i) w.WriteI32(1);
  w.EndSection(13);

  w.StartSection(14);
  for (int i = 0; i < nDeformers; ++i) w.WriteI32(1);
  w.EndSection(14);

  w.StartSection(15);
  for (const auto& d : deformers_) w.WriteI32(d.parentPartIdx);
  w.EndSection(15);

  w.StartSection(16);
  for (const auto& d : deformers_) w.WriteI32(d.parentDeformerIdx);
  w.EndSection(16);

  w.StartSection(17);
  for (const auto& d : deformers_) w.WriteI32(d.type);
  w.EndSection(17);

  w.StartSection(18);
  for (const auto& d : deformers_) w.WriteI32(d.localIdx);
  w.EndSection(18);

  // sec 19..24: Warps
  w.StartSection(19);
  for (const auto& wr : warps_) w.WriteI32(wr.bindingIdx);
  w.EndSection(19);

  w.StartSection(20);
  for (int32_t v : warpKfOff) w.WriteI32(v);
  w.EndSection(20);

  w.StartSection(21);
  for (int32_t v : warpKfLen) w.WriteI32(v);
  w.EndSection(21);

  w.StartSection(22);
  for (int32_t v : warpVertCount) w.WriteI32(v);
  w.EndSection(22);

  w.StartSection(23);
  for (const auto& wr : warps_) w.WriteI32(wr.rows);
  w.EndSection(23);

  w.StartSection(24);
  for (const auto& wr : warps_) w.WriteI32(wr.cols);
  w.EndSection(24);

  // sec 25..28: Rotations
  w.StartSection(25);
  for (const auto& rt : rotations_) w.WriteI32(rt.bindingIdx);
  w.EndSection(25);

  w.StartSection(26);
  for (int32_t v : rotKfOff) w.WriteI32(v);
  w.EndSection(26);

  w.StartSection(27);
  for (int32_t v : rotKfLen) w.WriteI32(v);
  w.EndSection(27);

  w.StartSection(28);
  for (const auto& rt : rotations_) w.WriteF32(rt.baseAngle);
  w.EndSection(28);

  // sec 29..48: ArtMeshes
  for (size_t s = 29; s <= 32; ++s) {
    w.StartSection(s);
    w.WriteZeros(static_cast<size_t>(nMeshes) * 8);
    w.EndSection(s);
  }

  w.StartSection(33);
  for (const auto& am : meshes_) w.WriteFixedStr64(am.id);
  w.EndSection(33);

  w.StartSection(34);
  for (const auto& am : meshes_) w.WriteI32(am.bindingIdx);
  w.EndSection(34);

  w.StartSection(35);
  for (int32_t v : meshKfOff) w.WriteI32(v);
  w.EndSection(35);

  w.StartSection(36);
  for (int32_t v : meshKfLen) w.WriteI32(v);
  w.EndSection(36);

  w.StartSection(37);
  for (int i = 0; i < nMeshes; ++i) w.WriteI32(1);
  w.EndSection(37);

  w.StartSection(38);
  for (int i = 0; i < nMeshes; ++i) w.WriteI32(1);
  w.EndSection(38);

  w.StartSection(39);
  for (const auto& am : meshes_) w.WriteI32(am.parentPartIdx);
  w.EndSection(39);

  w.StartSection(40);
  for (const auto& am : meshes_) w.WriteI32(am.parentDeformerIdx);
  w.EndSection(40);

  w.StartSection(41);
  for (const auto& am : meshes_) w.WriteI32(am.textureNo);
  w.EndSection(41);

  w.StartSection(42);
  for (const auto& am : meshes_) w.WriteU8(am.drawableFlag);
  w.EndSection(42);

  w.StartSection(43);
  for (const auto& am : meshes_) w.WriteI32(static_cast<int32_t>(am.uvsTopDown.size()));
  w.EndSection(43);

  w.StartSection(44);
  for (int32_t v : meshUvOff) w.WriteI32(v);
  w.EndSection(44);

  w.StartSection(45);
  for (int32_t v : meshIdxOff) w.WriteI32(v);
  w.EndSection(45);

  w.StartSection(46);
  for (int32_t v : meshIdxLen) w.WriteI32(v);
  w.EndSection(46);

  w.StartSection(47);
  for (int32_t v : meshMaskOff) w.WriteI32(v);
  w.EndSection(47);

  w.StartSection(48);
  for (int32_t v : meshMaskLen) w.WriteI32(v);
  w.EndSection(48);

  // sec 49..57: Parameters
  w.StartSection(49);
  w.WriteZeros(static_cast<size_t>(nParams) * 8);
  w.EndSection(49);

  w.StartSection(50);
  for (const auto& p : params_) w.WriteFixedStr64(p.id);
  w.EndSection(50);

  w.StartSection(51);
  for (const auto& p : params_) w.WriteF32(p.maxVal);
  w.EndSection(51);

  w.StartSection(52);
  for (const auto& p : params_) w.WriteF32(p.minVal);
  w.EndSection(52);

  w.StartSection(53);
  for (const auto& p : params_) w.WriteF32(p.defaultVal);
  w.EndSection(53);

  w.StartSection(54);
  for (const auto& p : params_) w.WriteI32(p.repeat ? 1 : 0);
  w.EndSection(54);

  w.StartSection(55);
  for (int i = 0; i < nParams; ++i) w.WriteI32(3);  // standard float parameter flag
  w.EndSection(55);

  w.StartSection(56);
  for (int32_t v : paramKtOff) w.WriteI32(v);
  w.EndSection(56);

  w.StartSection(57);
  for (int32_t v : paramKtLen) w.WriteI32(v);
  w.EndSection(57);

  // sec 58: PartKeyforms (drawOrder)
  w.StartSection(58);
  for (int i = 0; i < nParts; ++i) w.WriteF32(0.0f);
  w.EndSection(58);

  // sec 59..60: WarpKeyforms
  w.StartSection(59);
  for (float v : warpKfOpacity) w.WriteF32(v);
  w.EndSection(59);

  w.StartSection(60);
  for (int32_t v : warpKfPosOff) w.WriteI32(v);
  w.EndSection(60);

  // sec 61..67: RotationKeyforms
  w.StartSection(61);
  for (float v : rotKfOpacity) w.WriteF32(v);
  w.EndSection(61);

  w.StartSection(62);
  for (float v : rotKfAngle) w.WriteF32(v);
  w.EndSection(62);

  w.StartSection(63);
  for (float v : rotKfOriginX) w.WriteF32(v);
  w.EndSection(63);

  w.StartSection(64);
  for (float v : rotKfOriginY) w.WriteF32(v);
  w.EndSection(64);

  w.StartSection(65);
  for (float v : rotKfScale) w.WriteF32(v);
  w.EndSection(65);

  w.StartSection(66);
  for (int32_t v : rotKfReflectX) w.WriteI32(v);
  w.EndSection(66);

  w.StartSection(67);
  for (int32_t v : rotKfReflectY) w.WriteI32(v);
  w.EndSection(67);

  // sec 68..70: ArtMeshKeyforms
  w.StartSection(68);
  for (float v : meshKfOpacity) w.WriteF32(v);
  w.EndSection(68);

  w.StartSection(69);
  for (float v : meshKfDrawOrder) w.WriteF32(v);
  w.EndSection(69);

  w.StartSection(70);
  for (int32_t v : meshKfPosOff) w.WriteI32(v);
  w.EndSection(70);

  // sec 71: KeyformPositions
  w.StartSection(71);
  for (float v : keyPosXY) w.WriteF32(v);
  w.EndSection(71);

  // sec 72..77: Bindings & Keys
  w.StartSection(72);
  for (int32_t v : flatBindKtIdx) w.WriteI32(v);
  w.EndSection(72);

  w.StartSection(73);
  for (int32_t v : bindKtOff) w.WriteI32(v);
  w.EndSection(73);

  w.StartSection(74);
  for (int32_t v : bindKtLen) w.WriteI32(v);
  w.EndSection(74);

  w.StartSection(75);
  for (int32_t v : ktKeysOff) w.WriteI32(v);
  w.EndSection(75);

  w.StartSection(76);
  for (int32_t v : ktKeysLen) w.WriteI32(v);
  w.EndSection(76);

  w.StartSection(77);
  for (float v : flatKeys) w.WriteF32(v);
  w.EndSection(77);

  // sec 78..80: UVs, Indices, Masks
  w.StartSection(78);
  for (float v : flatUvs) w.WriteF32(v);
  w.EndSection(78);

  w.StartSection(79);
  for (uint16_t v : flatIndices) w.WriteU16(v);
  w.EndSection(79);

  w.StartSection(80);
  for (int32_t v : flatMasks) w.WriteI32(v);
  w.EndSection(80);

  // sec 81..85: DrawOrderGroups (1 group containing all ArtMeshes)
  w.StartSection(81); w.WriteI32(0); w.EndSection(81);
  w.StartSection(82); w.WriteI32(nMeshes); w.EndSection(82);
  w.StartSection(83); w.WriteI32(nMeshes); w.EndSection(83);
  w.StartSection(84); w.WriteI32(std::max(1000, maxDrawOrder)); w.EndSection(84);
  w.StartSection(85); w.WriteI32(std::min(0, minDrawOrder)); w.EndSection(85);

  // sec 86..88: DrawOrderGroupObjects (canonical tie-break order: back-to-front)
  w.StartSection(86);
  for (int i = 0; i < nMeshes; ++i) w.WriteI32(0);  // 0 = ArtMesh
  w.EndSection(86);

  w.StartSection(87);
  for (int i = 0; i < nMeshes; ++i) w.WriteI32(i);
  w.EndSection(87);

  w.StartSection(88);
  for (int i = 0; i < nMeshes; ++i) w.WriteI32(-1);
  w.EndSection(88);

  // sec 89..100: Glues (empty, 64-byte aligned slots)
  for (size_t s = 89; s <= 100; ++s) {
    w.StartSection(s);
    w.EndSection(s);
  }

  // sec 101: WarpQuadTransform (v2+)
  w.StartSection(101);
  for (const auto& wr : warps_) w.WriteI32(wr.quadTransform ? 1 : 0);
  w.EndSection(101);

  w.FinalizeOffsetTable();
  outBytes = std::move(w.buf);
  return true;
}

}  // namespace moc3_native
