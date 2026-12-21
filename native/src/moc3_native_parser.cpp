#include "moc3_native_parser.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>

namespace moc3_native {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;

// Section indices matching the open .moc3 v1..v6 wire layout
namespace sec {
constexpr size_t kCountInfo = 0;
constexpr size_t kCanvasInfo = 1;
constexpr size_t kPartId = 3;
constexpr size_t kPartBindingIdx = 4;
constexpr size_t kPartKeyformOff = 5;
constexpr size_t kPartKeyLen = 6;
constexpr size_t kPartVisible = 7;
constexpr size_t kPartEnable = 8;
constexpr size_t kPartParentPartIdx = 9;

constexpr size_t kDeformerId = 11;
constexpr size_t kDeformerBindingIdx = 12;
constexpr size_t kDeformerVisible = 13;
constexpr size_t kDeformerEnable = 14;
constexpr size_t kDeformerParentPartIdx = 15;
constexpr size_t kDeformerParentDeformerIdx = 16;
constexpr size_t kDeformerType = 17;
constexpr size_t kDeformerLocalIdx = 18;

constexpr size_t kWarpBindingIdx = 19;
constexpr size_t kWarpKeyformOff = 20;
constexpr size_t kWarpKeyLen = 21;
constexpr size_t kWarpVertexCount = 22;
constexpr size_t kWarpRow = 23;
constexpr size_t kWarpCol = 24;

constexpr size_t kRotBindingIdx = 25;
constexpr size_t kRotKeyformOff = 26;
constexpr size_t kRotKeyLen = 27;
constexpr size_t kRotBaseAngle = 28;

constexpr size_t kMeshId = 33;
constexpr size_t kMeshBindingIdx = 34;
constexpr size_t kMeshKeyformOff = 35;
constexpr size_t kMeshKeyLen = 36;
constexpr size_t kMeshVisible = 37;
constexpr size_t kMeshEnable = 38;
constexpr size_t kMeshParentPartIdx = 39;
constexpr size_t kMeshParentDeformerIdx = 40;
constexpr size_t kMeshTextureNo = 41;
constexpr size_t kMeshDrawableFlag = 42;
constexpr size_t kMeshVertexCount = 43;
constexpr size_t kMeshUvOff = 44;
constexpr size_t kMeshIdxOff = 45;
constexpr size_t kMeshIdxLen = 46;
constexpr size_t kMeshMaskOff = 47;
constexpr size_t kMeshMaskLen = 48;

constexpr size_t kParamId = 50;
constexpr size_t kParamMax = 51;
constexpr size_t kParamMin = 52;
constexpr size_t kParamDefault = 53;
constexpr size_t kParamRepeat = 54;
constexpr size_t kParamKeyTableOff = 56;
constexpr size_t kParamKeyTableLen = 57;

constexpr size_t kPartKeyDrawOrder = 58;
constexpr size_t kWarpKeyOpacity = 59;
constexpr size_t kWarpKeyPosOff = 60;

constexpr size_t kRotKeyOpacity = 61;
constexpr size_t kRotKeyAngle = 62;
constexpr size_t kRotKeyOriginX = 63;
constexpr size_t kRotKeyOriginY = 64;
constexpr size_t kRotKeyScale = 65;
constexpr size_t kRotKeyReflectX = 66;
constexpr size_t kRotKeyReflectY = 67;

constexpr size_t kMeshKeyOpacity = 68;
constexpr size_t kMeshKeyDrawOrder = 69;
constexpr size_t kMeshKeyPosOff = 70;

constexpr size_t kKeyPosXY = 71;
constexpr size_t kKeyTableIdx = 72;
constexpr size_t kBindingKeyTableOff = 73;
constexpr size_t kBindingKeyTableLen = 74;
constexpr size_t kKeyTableKeysOff = 75;
constexpr size_t kKeyTableKeysLen = 76;
constexpr size_t kKeysKey = 77;
constexpr size_t kUvXY = 78;
constexpr size_t kIdxIdx = 79;
constexpr size_t kMaskMeshIdx = 80;
constexpr size_t kDrawGroupObjType = 86;
constexpr size_t kDrawGroupObjIdx = 87;

constexpr size_t kGlueBindingIdx = 91;
constexpr size_t kGlueKeyformOff = 92;
constexpr size_t kGlueKeyLen = 93;
constexpr size_t kGlueMeshA = 94;
constexpr size_t kGlueMeshB = 95;
constexpr size_t kGlueInfoOff = 96;
constexpr size_t kGlueInfoLen = 97;
constexpr size_t kGlueInfoWeight = 98;
constexpr size_t kGlueInfoPosIdx = 99;
constexpr size_t kGlueKeyIntensity = 100;

constexpr size_t kWarpQuadTransform = 101;  // v2+

constexpr size_t kWarpKeyColorOff = 105;  // v4+
constexpr size_t kRotKeyColorOff = 106;
constexpr size_t kMeshKeyColorOff = 107;
constexpr size_t kKeyMulColorR = 108;
constexpr size_t kKeyMulColorG = 109;
constexpr size_t kKeyMulColorB = 110;
constexpr size_t kKeyScrColorR = 111;
constexpr size_t kKeyScrColorG = 112;
constexpr size_t kKeyScrColorB = 113;
constexpr size_t kParamType = 114;
constexpr size_t kParamBlendKeyTableOff = 115;
constexpr size_t kParamBlendKeyTableLen = 116;
constexpr size_t kBlendKeyTableKeysOff = 117;
constexpr size_t kBlendKeyTableKeysLen = 118;
constexpr size_t kBlendKeyTableBaseKeyIdx = 119;
constexpr size_t kBlendBindingKeyTableIdx = 120;
constexpr size_t kBlendBindingKeyBsOff = 121;
constexpr size_t kBlendBindingKeyBsLen = 122;
constexpr size_t kBlendBindingConstraintOff = 123;
constexpr size_t kBlendBindingConstraintLen = 124;
constexpr size_t kBsWarpTargetIdx = 125;
constexpr size_t kBsWarpBindingOff = 126;
constexpr size_t kBsWarpBindingLen = 127;
constexpr size_t kBsMeshTargetIdx = 128;
constexpr size_t kBsMeshBindingOff = 129;
constexpr size_t kBsMeshBindingLen = 130;
constexpr size_t kBlendConstraintIdx = 131;
constexpr size_t kBlendConstraintParamIdx = 132;
constexpr size_t kBlendConstraintValOff = 133;
constexpr size_t kBlendConstraintValLen = 134;
constexpr size_t kBlendConstraintValKey = 135;
constexpr size_t kBlendConstraintValWeight = 136;

constexpr size_t kWarpKeyMulColorOff = 137;  // v5+
constexpr size_t kWarpKeyScrColorOff = 138;
constexpr size_t kRotKeyMulColorOff = 139;
constexpr size_t kRotKeyScrColorOff = 140;
constexpr size_t kMeshKeyMulColorOff = 141;
constexpr size_t kMeshKeyScrColorOff = 142;
constexpr size_t kBsPartTargetIdx = 143;
constexpr size_t kBsPartBindingOff = 144;
constexpr size_t kBsPartBindingLen = 145;
constexpr size_t kBsRotTargetIdx = 146;
constexpr size_t kBsRotBindingOff = 147;
constexpr size_t kBsRotBindingLen = 148;
constexpr size_t kBsGlueTargetIdx = 149;
constexpr size_t kBsGlueBindingOff = 150;
constexpr size_t kBsGlueBindingLen = 151;

constexpr size_t kMeshBlendMode = 153;  // v6+
}  // namespace sec

struct BinReader {
  const uint8_t* data = nullptr;
  size_t size = 0;

  bool Check(size_t off, size_t len) const {
    return off <= size && len <= size - off;
  }

  uint8_t U8(size_t off) const {
    return Check(off, 1) ? data[off] : 0;
  }

  uint16_t U16(size_t off) const {
    if (!Check(off, 2)) return 0;
    uint16_t v = 0;
    std::memcpy(&v, data + off, 2);
    return v;
  }

  int32_t I32(size_t off) const {
    if (!Check(off, 4)) return 0;
    int32_t v = 0;
    std::memcpy(&v, data + off, 4);
    return v;
  }

  uint32_t U32(size_t off) const {
    if (!Check(off, 4)) return 0;
    uint32_t v = 0;
    std::memcpy(&v, data + off, 4);
    return v;
  }

  float F32(size_t off) const {
    if (!Check(off, 4)) return 0.0f;
    float v = 0.0f;
    std::memcpy(&v, data + off, 4);
    return v;
  }

  std::string FixedStr(size_t off, size_t maxLen) const {
    if (!Check(off, maxLen)) return {};
    size_t n = 0;
    while (n < maxLen && data[off + n] != 0) ++n;
    return std::string(reinterpret_cast<const char*>(data + off), n);
  }
};

std::vector<int> BuildTopoOrder(const std::vector<int>& parents) {
  const int n = static_cast<int>(parents.size());
  std::vector<int> order;
  order.reserve(static_cast<size_t>(n));
  std::vector<uint8_t> state(static_cast<size_t>(n), 0);  // 0=unvisited, 1=visiting, 2=done

  auto visit = [&](auto&& self, int u) -> void {
    if (u < 0 || u >= n || state[static_cast<size_t>(u)] != 0) return;
    state[static_cast<size_t>(u)] = 1;
    const int p = parents[static_cast<size_t>(u)];
    if (p >= 0 && p < n && state[static_cast<size_t>(p)] == 0) {
      self(self, p);
    }
    state[static_cast<size_t>(u)] = 2;
    order.push_back(u);
  };

  for (int i = 0; i < n; ++i) {
    if (state[static_cast<size_t>(i)] == 0) visit(visit, i);
  }
  return order;
}

}  // namespace

bool NativeMoc3Model::LoadFromMemory(const uint8_t* data, size_t size, std::string& err) {
  if (!data || size < 64) {
    err = "MOC3 buffer smaller than 64-byte header.";
    return false;
  }
  if (std::memcmp(data, "MOC3", 4) != 0) {
    err = "Invalid MOC3 magic header (expected \"MOC3\").";
    return false;
  }

  const uint8_t ver = data[4];
  const uint8_t endian = data[5];
  if (ver < 1 || ver > 6) {
    err = "Unsupported MOC3 version: " + std::to_string(ver);
    return false;
  }
  if (endian != 0) {
    err = "Big-endian MOC3 files are not supported.";
    return false;
  }

  mocVersion_ = ver;
  BinReader r{data, size};

  const size_t offsetCount = (ver >= 6) ? 480 : 160;
  if (size < 64 + offsetCount * 4) {
    err = "MOC3 buffer too small for section offset table.";
    return false;
  }

  std::vector<uint32_t> off(offsetCount, 0);
  for (size_t i = 0; i < offsetCount; ++i) {
    off[i] = r.U32(64 + i * 4);
  }

  auto hasSec = [&](size_t s) -> bool {
    return s < off.size() && off[s] > 0 && static_cast<size_t>(off[s]) < size;
  };

  // Count info (section 0)
  const size_t countInts = (ver >= 5) ? 64 : 32;
  const size_t countOff = off[sec::kCountInfo];
  if (!r.Check(countOff, countInts * 4)) {
    err = "MOC3 count_info section out of bounds.";
    return false;
  }
  std::vector<int32_t> cnt(64, 0);
  for (size_t i = 0; i < countInts; ++i) {
    cnt[i] = r.I32(countOff + i * 4);
    if (cnt[i] < 0) {
      err = "MOC3 count_info contains negative entry at index " + std::to_string(i);
      return false;
    }
  }

  const int nParts = cnt[0];
  const int nDeformers = cnt[1];
  const int nWarps = cnt[2];
  const int nRotations = cnt[3];
  const int nMeshes = cnt[4];
  const int nParams = cnt[5];
  const int nPartKfs = cnt[6];
  const int nWarpKfs = cnt[7];
  const int nRotKfs = cnt[8];
  const int nMeshKfs = cnt[9];
  const int nKeyPos = cnt[10];
  const int nKeyTableIdx = cnt[11];
  const int nBindings = cnt[12];
  const int nKeyTables = cnt[13];
  const int nKeys = cnt[14];
  const int nUvs = cnt[15];
  const int nIndices = cnt[16];
  const int nMasks = cnt[17];
  const int nDrawItems = cnt[19];
  const int nGlues = cnt[20];
  const int nGlueInfo = cnt[21];
  const int nGlueKfs = cnt[22];
  const int nMulColors = cnt[23];
  const int nScrColors = cnt[24];
  const int nBlendKeyTables = cnt[25];
  const int nBlendBindings = cnt[26];
  const int nBsWarps = cnt[27];
  const int nBsMeshes = cnt[28];
  const int nBsConstraintIdx = cnt[29];
  const int nBsConstraints = cnt[30];
  const int nBsConstraintVals = cnt[31];
  const int nBsParts = (ver >= 5) ? cnt[32] : 0;
  const int nBsRots = (ver >= 5) ? cnt[33] : 0;
  const int nBsGlues = (ver >= 5) ? cnt[34] : 0;

  // Canvas info (section 1)
  const size_t canvasOff = off[sec::kCanvasInfo];
  if (!r.Check(canvasOff, 24)) {
    err = "MOC3 canvas_info section out of bounds.";
    return false;
  }
  pixelsPerUnit_ = r.F32(canvasOff + 0);
  canvasOriginX_ = r.F32(canvasOff + 4);
  canvasOriginY_ = r.F32(canvasOff + 8);
  canvasWidth_ = r.F32(canvasOff + 12);
  canvasHeight_ = r.F32(canvasOff + 16);
  canvasFlag_ = r.U8(canvasOff + 20);
  if (!std::isfinite(pixelsPerUnit_) || pixelsPerUnit_ <= 0.0f) {
    err = "Invalid MOC3 pixelsPerUnit.";
    return false;
  }

  // Raw float pool for keyform positions
  keyPosXY_.resize(static_cast<size_t>(nKeyPos));
  if (nKeyPos > 0) {
    const size_t base = off[sec::kKeyPosXY];
    if (!r.Check(base, static_cast<size_t>(nKeyPos) * 4)) {
      err = "MOC3 key_pos_src.xy out of bounds.";
      return false;
    }
    std::memcpy(keyPosXY_.data(), data + base, static_cast<size_t>(nKeyPos) * 4);
  }

  // Parameters
  params_.resize(static_cast<size_t>(nParams));
  paramValues_.resize(static_cast<size_t>(nParams), 0.0f);
  std::vector<int> keyTableOwners(static_cast<size_t>(nKeyTables), -1);
  std::vector<int> blendKeyTableOwners(static_cast<size_t>(nBlendKeyTables), -1);

  for (int p = 0; p < nParams; ++p) {
    auto& pd = params_[static_cast<size_t>(p)];
    pd.id = r.FixedStr(off[sec::kParamId] + static_cast<size_t>(p) * 64, 64);
    if (pd.id.empty()) pd.id = "Param" + std::to_string(p);
    pd.maxVal = r.F32(off[sec::kParamMax] + static_cast<size_t>(p) * 4);
    pd.minVal = r.F32(off[sec::kParamMin] + static_cast<size_t>(p) * 4);
    pd.defaultVal = r.F32(off[sec::kParamDefault] + static_cast<size_t>(p) * 4);
    if (hasSec(sec::kParamRepeat)) {
      pd.repeat = r.I32(off[sec::kParamRepeat] + static_cast<size_t>(p) * 4) != 0;
    }
    if (ver >= 4 && hasSec(sec::kParamType)) {
      pd.type = r.I32(off[sec::kParamType] + static_cast<size_t>(p) * 4);
    }
    paramValues_[static_cast<size_t>(p)] = pd.defaultVal;

    const int ktOff = r.I32(off[sec::kParamKeyTableOff] + static_cast<size_t>(p) * 4);
    const int ktLen = r.I32(off[sec::kParamKeyTableLen] + static_cast<size_t>(p) * 4);
    for (int k = 0; k < ktLen; ++k) {
      const int idx = ktOff + k;
      if (idx >= 0 && idx < nKeyTables && keyTableOwners[static_cast<size_t>(idx)] < 0) {
        keyTableOwners[static_cast<size_t>(idx)] = p;
      }
    }

    if (ver >= 4 && nBlendKeyTables > 0 && hasSec(sec::kParamBlendKeyTableOff) &&
        hasSec(sec::kParamBlendKeyTableLen)) {
      const int bktOff = r.I32(off[sec::kParamBlendKeyTableOff] + static_cast<size_t>(p) * 4);
      const int bktLen = r.I32(off[sec::kParamBlendKeyTableLen] + static_cast<size_t>(p) * 4);
      for (int k = 0; k < bktLen; ++k) {
        const int idx = bktOff + k;
        if (idx >= 0 && idx < nBlendKeyTables && blendKeyTableOwners[static_cast<size_t>(idx)] < 0) {
          blendKeyTableOwners[static_cast<size_t>(idx)] = p;
        }
      }
    }
  }

  // Key tables
  keyTables_.resize(static_cast<size_t>(nKeyTables));
  for (int kt = 0; kt < nKeyTables; ++kt) {
    auto& td = keyTables_[static_cast<size_t>(kt)];
    td.ownerParamIdx = keyTableOwners[static_cast<size_t>(kt)];
    const int kOff = r.I32(off[sec::kKeyTableKeysOff] + static_cast<size_t>(kt) * 4);
    const int kLen = r.I32(off[sec::kKeyTableKeysLen] + static_cast<size_t>(kt) * 4);
    if (kOff >= 0 && kLen > 0 && kOff + kLen <= nKeys) {
      td.keys.resize(static_cast<size_t>(kLen));
      for (int i = 0; i < kLen; ++i) {
        td.keys[static_cast<size_t>(i)] =
            r.F32(off[sec::kKeysKey] + static_cast<size_t>(kOff + i) * 4);
      }
    }
  }

  // Bindings
  bindings_.resize(static_cast<size_t>(nBindings));
  for (int b = 0; b < nBindings; ++b) {
    const int ktOff = r.I32(off[sec::kBindingKeyTableOff] + static_cast<size_t>(b) * 4);
    const int ktLen = r.I32(off[sec::kBindingKeyTableLen] + static_cast<size_t>(b) * 4);
    if (ktOff >= 0 && ktLen > 0 && ktOff + ktLen <= nKeyTableIdx) {
      auto& bd = bindings_[static_cast<size_t>(b)];
      bd.keyTableIndices.resize(static_cast<size_t>(ktLen));
      for (int i = 0; i < ktLen; ++i) {
        bd.keyTableIndices[static_cast<size_t>(i)] =
            r.I32(off[sec::kKeyTableIdx] + static_cast<size_t>(ktOff + i) * 4);
      }
    }
  }

  // BlendShape key tables, constraints & bindings (v4+)
  if (ver >= 4 && nBlendKeyTables > 0 && hasSec(sec::kBlendKeyTableKeysOff)) {
    blendKeyTables_.resize(static_cast<size_t>(nBlendKeyTables));
    for (int i = 0; i < nBlendKeyTables; ++i) {
      auto& bkt = blendKeyTables_[static_cast<size_t>(i)];
      bkt.ownerParamIdx = blendKeyTableOwners[static_cast<size_t>(i)];
      const int kOff = r.I32(off[sec::kBlendKeyTableKeysOff] + static_cast<size_t>(i) * 4);
      const int kLen = r.I32(off[sec::kBlendKeyTableKeysLen] + static_cast<size_t>(i) * 4);
      bkt.baseKeyIdx = r.I32(off[sec::kBlendKeyTableBaseKeyIdx] + static_cast<size_t>(i) * 4);
      if (kOff >= 0 && kLen > 0 && kOff + kLen <= nKeys) {
        bkt.keys.resize(static_cast<size_t>(kLen));
        for (int k = 0; k < kLen; ++k) {
          bkt.keys[static_cast<size_t>(k)] =
              r.F32(off[sec::kKeysKey] + static_cast<size_t>(kOff + k) * 4);
        }
      }
    }
  }

  if (ver >= 4 && nBsConstraints > 0 && hasSec(sec::kBlendConstraintParamIdx)) {
    blendConstraints_.resize(static_cast<size_t>(nBsConstraints));
    for (int i = 0; i < nBsConstraints; ++i) {
      auto& bc = blendConstraints_[static_cast<size_t>(i)];
      bc.paramIdx = r.I32(off[sec::kBlendConstraintParamIdx] + static_cast<size_t>(i) * 4);
      const int vOff = r.I32(off[sec::kBlendConstraintValOff] + static_cast<size_t>(i) * 4);
      const int vLen = r.I32(off[sec::kBlendConstraintValLen] + static_cast<size_t>(i) * 4);
      if (vOff >= 0 && vLen > 0 && vOff + vLen <= nBsConstraintVals) {
        bc.keys.resize(static_cast<size_t>(vLen));
        bc.weights.resize(static_cast<size_t>(vLen));
        for (int k = 0; k < vLen; ++k) {
          bc.keys[static_cast<size_t>(k)] =
              r.F32(off[sec::kBlendConstraintValKey] + static_cast<size_t>(vOff + k) * 4);
          bc.weights[static_cast<size_t>(k)] =
              r.F32(off[sec::kBlendConstraintValWeight] + static_cast<size_t>(vOff + k) * 4);
        }
      }
    }
  }

  if (ver >= 4 && nBlendBindings > 0 && hasSec(sec::kBlendBindingKeyTableIdx)) {
    blendBindings_.resize(static_cast<size_t>(nBlendBindings));
    for (int b = 0; b < nBlendBindings; ++b) {
      auto& bb = blendBindings_[static_cast<size_t>(b)];
      bb.keyTableIdx = r.I32(off[sec::kBlendBindingKeyTableIdx] + static_cast<size_t>(b) * 4);
      bb.keyBsOff = r.I32(off[sec::kBlendBindingKeyBsOff] + static_cast<size_t>(b) * 4);
      bb.keyBsLen = r.I32(off[sec::kBlendBindingKeyBsLen] + static_cast<size_t>(b) * 4);
      const int cOff = r.I32(off[sec::kBlendBindingConstraintOff] + static_cast<size_t>(b) * 4);
      const int cLen = r.I32(off[sec::kBlendBindingConstraintLen] + static_cast<size_t>(b) * 4);
      if (cOff >= 0 && cLen > 0 && cOff + cLen <= nBsConstraintIdx) {
        bb.constraintIndices.resize(static_cast<size_t>(cLen));
        for (int c = 0; c < cLen; ++c) {
          bb.constraintIndices[static_cast<size_t>(c)] =
              r.I32(off[sec::kBlendConstraintIdx] + static_cast<size_t>(cOff + c) * 4);
        }
      }
    }
  }

  auto readMulColor = [&](int idx) -> ColorRgb {
    if (ver < 4 || idx < 0 || idx >= nMulColors || !hasSec(sec::kKeyMulColorR)) {
      return {1.0f, 1.0f, 1.0f};
    }
    return {
        r.F32(off[sec::kKeyMulColorR] + static_cast<size_t>(idx) * 4),
        r.F32(off[sec::kKeyMulColorG] + static_cast<size_t>(idx) * 4),
        r.F32(off[sec::kKeyMulColorB] + static_cast<size_t>(idx) * 4),
    };
  };

  auto readScrColor = [&](int idx) -> ColorRgb {
    if (ver < 4 || idx < 0 || idx >= nScrColors || !hasSec(sec::kKeyScrColorR)) {
      return {0.0f, 0.0f, 0.0f};
    }
    return {
        r.F32(off[sec::kKeyScrColorR] + static_cast<size_t>(idx) * 4),
        r.F32(off[sec::kKeyScrColorG] + static_cast<size_t>(idx) * 4),
        r.F32(off[sec::kKeyScrColorB] + static_cast<size_t>(idx) * 4),
    };
  };

  // Parts
  parts_.resize(static_cast<size_t>(nParts));
  partOpacities_.assign(static_cast<size_t>(nParts), 1.0f);
  partEffectiveOpacities_.assign(static_cast<size_t>(nParts), 1.0f);
  std::vector<int> partParents(static_cast<size_t>(nParts), -1);
  for (int i = 0; i < nParts; ++i) {
    auto& pt = parts_[static_cast<size_t>(i)];
    pt.id = r.FixedStr(off[sec::kPartId] + static_cast<size_t>(i) * 64, 64);
    if (pt.id.empty()) pt.id = "Part" + std::to_string(i);
    pt.bindingIdx = r.I32(off[sec::kPartBindingIdx] + static_cast<size_t>(i) * 4);
    pt.keyformOff = r.I32(off[sec::kPartKeyformOff] + static_cast<size_t>(i) * 4);
    pt.keyLen = r.I32(off[sec::kPartKeyLen] + static_cast<size_t>(i) * 4);
    pt.visible = r.I32(off[sec::kPartVisible] + static_cast<size_t>(i) * 4) != 0;
    pt.enable = r.I32(off[sec::kPartEnable] + static_cast<size_t>(i) * 4) != 0;
    pt.parentPartIdx = r.I32(off[sec::kPartParentPartIdx] + static_cast<size_t>(i) * 4);
    partParents[static_cast<size_t>(i)] = pt.parentPartIdx;
    // Note: in Cubism Core, part opacities initialize to 1.0f (or 0.0f if part is marked invisible)
    partOpacities_[static_cast<size_t>(i)] = pt.visible ? 1.0f : 0.0f;
  }
  partTopoOrder_ = BuildTopoOrder(partParents);

  partKeyDrawOrders_.resize(static_cast<size_t>(nPartKfs));
  for (int i = 0; i < nPartKfs; ++i) {
    partKeyDrawOrders_[static_cast<size_t>(i)] =
        r.F32(off[sec::kPartKeyDrawOrder] + static_cast<size_t>(i) * 4);
  }

  // Deformers
  deformers_.resize(static_cast<size_t>(nDeformers));
  std::vector<int> defParents(static_cast<size_t>(nDeformers), -1);
  for (int i = 0; i < nDeformers; ++i) {
    auto& df = deformers_[static_cast<size_t>(i)];
    df.id = r.FixedStr(off[sec::kDeformerId] + static_cast<size_t>(i) * 64, 64);
    df.bindingIdx = r.I32(off[sec::kDeformerBindingIdx] + static_cast<size_t>(i) * 4);
    df.visible = r.I32(off[sec::kDeformerVisible] + static_cast<size_t>(i) * 4) != 0;
    df.enable = r.I32(off[sec::kDeformerEnable] + static_cast<size_t>(i) * 4) != 0;
    df.parentPartIdx = r.I32(off[sec::kDeformerParentPartIdx] + static_cast<size_t>(i) * 4);
    df.parentDeformerIdx = r.I32(off[sec::kDeformerParentDeformerIdx] + static_cast<size_t>(i) * 4);
    df.type = r.I32(off[sec::kDeformerType] + static_cast<size_t>(i) * 4);
    df.localIdx = r.I32(off[sec::kDeformerLocalIdx] + static_cast<size_t>(i) * 4);
    defParents[static_cast<size_t>(i)] = df.parentDeformerIdx;
  }
  deformerTopoOrder_ = BuildTopoOrder(defParents);

  // Warp keyforms
  warpKeyforms_.resize(static_cast<size_t>(nWarpKfs));
  for (int i = 0; i < nWarpKfs; ++i) {
    auto& wk = warpKeyforms_[static_cast<size_t>(i)];
    wk.opacity = r.F32(off[sec::kWarpKeyOpacity] + static_cast<size_t>(i) * 4);
    wk.posOff = r.I32(off[sec::kWarpKeyPosOff] + static_cast<size_t>(i) * 4);
    if (ver >= 5 && hasSec(sec::kWarpKeyMulColorOff)) {
      const int cIdx = r.I32(off[sec::kWarpKeyMulColorOff] + static_cast<size_t>(i) * 4);
      if (cIdx >= 0 && cIdx < nMulColors) {
        wk.mul = readMulColor(cIdx);
        wk.hasBsMul = true;
      }
    }
    if (ver >= 5 && hasSec(sec::kWarpKeyScrColorOff)) {
      const int cIdx = r.I32(off[sec::kWarpKeyScrColorOff] + static_cast<size_t>(i) * 4);
      if (cIdx >= 0 && cIdx < nScrColors) {
        wk.scr = readScrColor(cIdx);
        wk.hasBsScr = true;
      }
    }
  }

  // Warps
  warps_.resize(static_cast<size_t>(nWarps));
  for (int i = 0; i < nWarps; ++i) {
    auto& w = warps_[static_cast<size_t>(i)];
    w.bindingIdx = r.I32(off[sec::kWarpBindingIdx] + static_cast<size_t>(i) * 4);
    w.keyformOff = r.I32(off[sec::kWarpKeyformOff] + static_cast<size_t>(i) * 4);
    w.keyLen = r.I32(off[sec::kWarpKeyLen] + static_cast<size_t>(i) * 4);
    w.vertexCount = r.I32(off[sec::kWarpVertexCount] + static_cast<size_t>(i) * 4);
    w.rows = r.I32(off[sec::kWarpRow] + static_cast<size_t>(i) * 4);
    w.cols = r.I32(off[sec::kWarpCol] + static_cast<size_t>(i) * 4);
    w.quadTransform = (ver >= 2 && hasSec(sec::kWarpQuadTransform))
                          ? (r.I32(off[sec::kWarpQuadTransform] + static_cast<size_t>(i) * 4) != 0)
                          : false;
    // Populate v4+ base keyform colors from WARP_SRC_KEY_COLOR_OFF
    if (ver >= 4 && hasSec(sec::kWarpKeyColorOff)) {
      const int cBase = r.I32(off[sec::kWarpKeyColorOff] + static_cast<size_t>(i) * 4);
      if (cBase >= 0) {
        const int count = std::max(1, w.keyLen);
        for (int k = 0; k < count; ++k) {
          const int ki = w.keyformOff + k;
          if (ki >= 0 && ki < nWarpKfs) {
            warpKeyforms_[static_cast<size_t>(ki)].mul = readMulColor(cBase + k);
            warpKeyforms_[static_cast<size_t>(ki)].scr = readScrColor(cBase + k);
          }
        }
      }
    }
  }

  // Rotation keyforms
  rotationKeyforms_.resize(static_cast<size_t>(nRotKfs));
  for (int i = 0; i < nRotKfs; ++i) {
    auto& rk = rotationKeyforms_[static_cast<size_t>(i)];
    rk.opacity = r.F32(off[sec::kRotKeyOpacity] + static_cast<size_t>(i) * 4);
    rk.angle = r.F32(off[sec::kRotKeyAngle] + static_cast<size_t>(i) * 4);
    rk.originX = r.F32(off[sec::kRotKeyOriginX] + static_cast<size_t>(i) * 4);
    rk.originY = r.F32(off[sec::kRotKeyOriginY] + static_cast<size_t>(i) * 4);
    rk.scale = r.F32(off[sec::kRotKeyScale] + static_cast<size_t>(i) * 4);
    rk.reflectX = r.I32(off[sec::kRotKeyReflectX] + static_cast<size_t>(i) * 4) != 0;
    rk.reflectY = r.I32(off[sec::kRotKeyReflectY] + static_cast<size_t>(i) * 4) != 0;
    if (ver >= 5 && hasSec(sec::kRotKeyMulColorOff)) {
      const int cIdx = r.I32(off[sec::kRotKeyMulColorOff] + static_cast<size_t>(i) * 4);
      if (cIdx >= 0 && cIdx < nMulColors) {
        rk.mul = readMulColor(cIdx);
        rk.hasBsMul = true;
      }
    }
    if (ver >= 5 && hasSec(sec::kRotKeyScrColorOff)) {
      const int cIdx = r.I32(off[sec::kRotKeyScrColorOff] + static_cast<size_t>(i) * 4);
      if (cIdx >= 0 && cIdx < nScrColors) {
        rk.scr = readScrColor(cIdx);
        rk.hasBsScr = true;
      }
    }
  }

  // Rotations
  rotations_.resize(static_cast<size_t>(nRotations));
  for (int i = 0; i < nRotations; ++i) {
    auto& rot = rotations_[static_cast<size_t>(i)];
    rot.bindingIdx = r.I32(off[sec::kRotBindingIdx] + static_cast<size_t>(i) * 4);
    rot.keyformOff = r.I32(off[sec::kRotKeyformOff] + static_cast<size_t>(i) * 4);
    rot.keyLen = r.I32(off[sec::kRotKeyLen] + static_cast<size_t>(i) * 4);
    rot.baseAngle = r.F32(off[sec::kRotBaseAngle] + static_cast<size_t>(i) * 4);
    if (ver >= 4 && hasSec(sec::kRotKeyColorOff)) {
      const int cBase = r.I32(off[sec::kRotKeyColorOff] + static_cast<size_t>(i) * 4);
      if (cBase >= 0) {
        const int count = std::max(1, rot.keyLen);
        for (int k = 0; k < count; ++k) {
          const int ki = rot.keyformOff + k;
          if (ki >= 0 && ki < nRotKfs) {
            rotationKeyforms_[static_cast<size_t>(ki)].mul = readMulColor(cBase + k);
            rotationKeyforms_[static_cast<size_t>(ki)].scr = readScrColor(cBase + k);
          }
        }
      }
    }
  }

  // Link deformerIdx back onto warps & rotations
  for (int d = 0; d < nDeformers; ++d) {
    const auto& df = deformers_[static_cast<size_t>(d)];
    if (df.type == 0 && df.localIdx >= 0 && df.localIdx < nWarps) {
      warps_[static_cast<size_t>(df.localIdx)].deformerIdx = d;
    } else if (df.type != 0 && df.localIdx >= 0 && df.localIdx < nRotations) {
      rotations_[static_cast<size_t>(df.localIdx)].deformerIdx = d;
    }
  }

  // ArtMesh keyforms
  meshKeyforms_.resize(static_cast<size_t>(nMeshKfs));
  for (int i = 0; i < nMeshKfs; ++i) {
    auto& mk = meshKeyforms_[static_cast<size_t>(i)];
    mk.opacity = r.F32(off[sec::kMeshKeyOpacity] + static_cast<size_t>(i) * 4);
    mk.drawOrder = r.F32(off[sec::kMeshKeyDrawOrder] + static_cast<size_t>(i) * 4);
    mk.posOff = r.I32(off[sec::kMeshKeyPosOff] + static_cast<size_t>(i) * 4);
    if (ver >= 5 && hasSec(sec::kMeshKeyMulColorOff)) {
      const int cIdx = r.I32(off[sec::kMeshKeyMulColorOff] + static_cast<size_t>(i) * 4);
      if (cIdx >= 0 && cIdx < nMulColors) {
        mk.mul = readMulColor(cIdx);
        mk.hasBsMul = true;
      }
    }
    if (ver >= 5 && hasSec(sec::kMeshKeyScrColorOff)) {
      const int cIdx = r.I32(off[sec::kMeshKeyScrColorOff] + static_cast<size_t>(i) * 4);
      if (cIdx >= 0 && cIdx < nScrColors) {
        mk.scr = readScrColor(cIdx);
        mk.hasBsScr = true;
      }
    }
  }

  // ArtMeshes
  meshes_.resize(static_cast<size_t>(nMeshes));
  for (int m = 0; m < nMeshes; ++m) {
    auto& am = meshes_[static_cast<size_t>(m)];
    am.id = r.FixedStr(off[sec::kMeshId] + static_cast<size_t>(m) * 64, 64);
    if (am.id.empty()) am.id = "ArtMesh" + std::to_string(m);
    am.bindingIdx = r.I32(off[sec::kMeshBindingIdx] + static_cast<size_t>(m) * 4);
    am.keyformOff = r.I32(off[sec::kMeshKeyformOff] + static_cast<size_t>(m) * 4);
    am.keyLen = r.I32(off[sec::kMeshKeyLen] + static_cast<size_t>(m) * 4);
    am.visible = r.I32(off[sec::kMeshVisible] + static_cast<size_t>(m) * 4) != 0;
    am.enable = r.I32(off[sec::kMeshEnable] + static_cast<size_t>(m) * 4) != 0;
    am.parentPartIdx = r.I32(off[sec::kMeshParentPartIdx] + static_cast<size_t>(m) * 4);
    am.parentDeformerIdx = r.I32(off[sec::kMeshParentDeformerIdx] + static_cast<size_t>(m) * 4);
    am.textureNo = r.I32(off[sec::kMeshTextureNo] + static_cast<size_t>(m) * 4);
    am.drawableFlag = r.U8(off[sec::kMeshDrawableFlag] + static_cast<size_t>(m));
    if (ver >= 6 && hasSec(sec::kMeshBlendMode)) {
      am.blendMode = r.I32(off[sec::kMeshBlendMode] + static_cast<size_t>(m) * 4);
    } else {
      am.blendMode = -1;
    }

    am.vertexCount = r.I32(off[sec::kMeshVertexCount] + static_cast<size_t>(m) * 4);
    const int uvOff = r.I32(off[sec::kMeshUvOff] + static_cast<size_t>(m) * 4);
    const int idxOff = r.I32(off[sec::kMeshIdxOff] + static_cast<size_t>(m) * 4);
    const int idxLen = r.I32(off[sec::kMeshIdxLen] + static_cast<size_t>(m) * 4);
    const int maskOff = r.I32(off[sec::kMeshMaskOff] + static_cast<size_t>(m) * 4);
    const int maskLen = r.I32(off[sec::kMeshMaskLen] + static_cast<size_t>(m) * 4);

    if (am.vertexCount > 0 && uvOff >= 0 && uvOff + am.vertexCount * 2 <= nUvs) {
      am.uvs.resize(static_cast<size_t>(am.vertexCount));
      const bool flipY = (canvasFlag_ & 1) == 0;
      for (int v = 0; v < am.vertexCount; ++v) {
        const float u = r.F32(off[sec::kUvXY] + static_cast<size_t>(uvOff + v * 2) * 4);
        const float vRaw = r.F32(off[sec::kUvXY] + static_cast<size_t>(uvOff + v * 2 + 1) * 4);
        // .moc3 stores UVs top-down when (canvasFlag & 1) == 0; Cubism Core exposes OpenGL bottom-up UVs
        am.uvs[static_cast<size_t>(v)] = {u, flipY ? (1.0f - vRaw) : vRaw};
      }
    }

    if (idxOff >= 0 && idxLen > 0 && idxOff + idxLen <= nIndices) {
      am.indices.resize(static_cast<size_t>(idxLen));
      for (int k = 0; k < idxLen; ++k) {
        am.indices[static_cast<size_t>(k)] =
            r.U16(off[sec::kIdxIdx] + static_cast<size_t>(idxOff + k) * 2);
      }
    }

    if (maskOff >= 0 && maskLen > 0 && maskOff + maskLen <= nMasks) {
      am.masks.reserve(static_cast<size_t>(maskLen));
      for (int k = 0; k < maskLen; ++k) {
        const int target = r.I32(off[sec::kMaskMeshIdx] + static_cast<size_t>(maskOff + k) * 4);
        if (target >= 0 && target < nMeshes) {
          am.masks.push_back(target);
        }
      }
    }

    if (ver >= 4 && hasSec(sec::kMeshKeyColorOff)) {
      const int cBase = r.I32(off[sec::kMeshKeyColorOff] + static_cast<size_t>(m) * 4);
      if (cBase >= 0) {
        const int count = std::max(1, am.keyLen);
        for (int k = 0; k < count; ++k) {
          const int ki = am.keyformOff + k;
          if (ki >= 0 && ki < nMeshKfs) {
            meshKeyforms_[static_cast<size_t>(ki)].mul = readMulColor(cBase + k);
            meshKeyforms_[static_cast<size_t>(ki)].scr = readScrColor(cBase + k);
          }
        }
      }
    }
  }

  // Draw group tie-break ranks (canonical Part/Layer z-order when drawOrders are equal)
  meshTieBreakRank_.resize(static_cast<size_t>(nMeshes));
  for (int m = 0; m < nMeshes; ++m) {
    meshTieBreakRank_[static_cast<size_t>(m)] = nMeshes - 1 - m;
  }
  if (nDrawItems > 0 && hasSec(sec::kDrawGroupObjType) && hasSec(sec::kDrawGroupObjIdx)) {
    int rank = 0;
    for (int it = 0; it < nDrawItems; ++it) {
      const int ty = r.I32(off[sec::kDrawGroupObjType] + static_cast<size_t>(it) * 4);
      const int idx = r.I32(off[sec::kDrawGroupObjIdx] + static_cast<size_t>(it) * 4);
      if (ty == 0 && idx >= 0 && idx < nMeshes) {
        meshTieBreakRank_[static_cast<size_t>(idx)] = rank++;
      }
    }
  }

  // Glues
  glues_.resize(static_cast<size_t>(nGlues));
  glueKeyIntensities_.resize(static_cast<size_t>(nGlueKfs), 0.0f);
  for (int i = 0; i < nGlueKfs; ++i) {
    glueKeyIntensities_[static_cast<size_t>(i)] =
        r.F32(off[sec::kGlueKeyIntensity] + static_cast<size_t>(i) * 4);
  }
  for (int g = 0; g < nGlues; ++g) {
    auto& gl = glues_[static_cast<size_t>(g)];
    gl.bindingIdx = r.I32(off[sec::kGlueBindingIdx] + static_cast<size_t>(g) * 4);
    gl.keyformOff = r.I32(off[sec::kGlueKeyformOff] + static_cast<size_t>(g) * 4);
    gl.keyLen = r.I32(off[sec::kGlueKeyLen] + static_cast<size_t>(g) * 4);
    gl.meshIdxA = r.I32(off[sec::kGlueMeshA] + static_cast<size_t>(g) * 4);
    gl.meshIdxB = r.I32(off[sec::kGlueMeshB] + static_cast<size_t>(g) * 4);
    const int iOff = r.I32(off[sec::kGlueInfoOff] + static_cast<size_t>(g) * 4);
    const int iLen = r.I32(off[sec::kGlueInfoLen] + static_cast<size_t>(g) * 4);
    if (iOff >= 0 && iLen >= 2 && (iLen & 1) == 0 && iOff + iLen <= nGlueInfo) {
      gl.pairs.reserve(static_cast<size_t>(iLen / 2));
      for (int p = 0; p < iLen; p += 2) {
        GluePair gp;
        gp.posA = r.U16(off[sec::kGlueInfoPosIdx] + static_cast<size_t>(iOff + p) * 2);
        gp.weightA = r.F32(off[sec::kGlueInfoWeight] + static_cast<size_t>(iOff + p) * 4);
        gp.posB = r.U16(off[sec::kGlueInfoPosIdx] + static_cast<size_t>(iOff + p + 1) * 2);
        gp.weightB = r.F32(off[sec::kGlueInfoWeight] + static_cast<size_t>(iOff + p + 1) * 4);
        gl.pairs.push_back(gp);
      }
    }
  }

  // Attach BlendShape binding ranges to their targets (v4+ warps/meshes, v5+ parts/rotations/glues)
  auto attachBs = [&](int count, size_t secTarget, size_t secOff, size_t secLen, auto&& addFn) {
    if (count <= 0 || !hasSec(secTarget) || !hasSec(secOff) || !hasSec(secLen)) return;
    for (int i = 0; i < count; ++i) {
      const int target = r.I32(off[secTarget] + static_cast<size_t>(i) * 4);
      const int bOff = r.I32(off[secOff] + static_cast<size_t>(i) * 4);
      const int bLen = r.I32(off[secLen] + static_cast<size_t>(i) * 4);
      for (int k = 0; k < bLen; ++k) {
        const int bIdx = bOff + k;
        if (bIdx >= 0 && bIdx < nBlendBindings) addFn(target, bIdx);
      }
    }
  };

  if (ver >= 4) {
    attachBs(nBsWarps, sec::kBsWarpTargetIdx, sec::kBsWarpBindingOff, sec::kBsWarpBindingLen,
             [&](int t, int b) {
               if (t >= 0 && t < nWarps) warps_[static_cast<size_t>(t)].bsBindingIndices.push_back(b);
             });
    attachBs(nBsMeshes, sec::kBsMeshTargetIdx, sec::kBsMeshBindingOff, sec::kBsMeshBindingLen,
             [&](int t, int b) {
               if (t >= 0 && t < nMeshes) meshes_[static_cast<size_t>(t)].bsBindingIndices.push_back(b);
             });
  }
  if (ver >= 5) {
    attachBs(nBsParts, sec::kBsPartTargetIdx, sec::kBsPartBindingOff, sec::kBsPartBindingLen,
             [&](int t, int b) {
               if (t >= 0 && t < nParts) parts_[static_cast<size_t>(t)].bsBindingIndices.push_back(b);
             });
    attachBs(nBsRots, sec::kBsRotTargetIdx, sec::kBsRotBindingOff, sec::kBsRotBindingLen,
             [&](int t, int b) {
               if (t >= 0 && t < nRotations) rotations_[static_cast<size_t>(t)].bsBindingIndices.push_back(b);
             });
    attachBs(nBsGlues, sec::kBsGlueTargetIdx, sec::kBsGlueBindingOff, sec::kBsGlueBindingLen,
             [&](int t, int b) {
               if (t >= 0 && t < nGlues) glues_[static_cast<size_t>(t)].bsBindingIndices.push_back(b);
             });
  }

  // Allocate runtime working buffers
  evalWarps_.resize(static_cast<size_t>(nWarps));
  for (int i = 0; i < nWarps; ++i) {
    const int ptCount = (warps_[static_cast<size_t>(i)].rows + 1) * (warps_[static_cast<size_t>(i)].cols + 1);
    evalWarps_[static_cast<size_t>(i)].points.resize(static_cast<size_t>(std::max(0, ptCount)));
  }
  evalRotations_.resize(static_cast<size_t>(nRotations));
  deformerEffectiveOpacities_.assign(static_cast<size_t>(nDeformers), 1.0f);
  deformerEffectiveMul_.assign(static_cast<size_t>(nDeformers), {1.0f, 1.0f, 1.0f});
  deformerEffectiveScr_.assign(static_cast<size_t>(nDeformers), {0.0f, 0.0f, 0.0f});

  meshWorldPositions_.resize(static_cast<size_t>(nMeshes));
  for (int m = 0; m < nMeshes; ++m) {
    meshWorldPositions_[static_cast<size_t>(m)].resize(
        static_cast<size_t>(std::max(0, meshes_[static_cast<size_t>(m)].vertexCount)));
  }
  meshOpacities_.assign(static_cast<size_t>(nMeshes), 1.0f);
  meshDrawOrders_.assign(static_cast<size_t>(nMeshes), 0);
  meshRenderOrders_.assign(static_cast<size_t>(nMeshes), 0);
  meshDynamicFlags_.assign(static_cast<size_t>(nMeshes), 0);
  meshMulColors_.assign(static_cast<size_t>(nMeshes), {1.0f, 1.0f, 1.0f, 1.0f});
  meshScrColors_.assign(static_cast<size_t>(nMeshes), {0.0f, 0.0f, 0.0f, 0.0f});

  Update();
  return true;
}

float NativeMoc3Model::NormalizedParamValue(int paramIdx) const {
  if (paramIdx < 0 || paramIdx >= static_cast<int>(params_.size())) return 0.0f;
  const auto& pd = params_[static_cast<size_t>(paramIdx)];
  float v = paramValues_[static_cast<size_t>(paramIdx)];
  if (!std::isfinite(v)) v = pd.defaultVal;
  if (pd.repeat) {
    const float span = pd.maxVal - pd.minVal;
    if (span > 1e-6f) {
      float rel = std::fmod(v - pd.minVal, span);
      if (rel < 0.0f) rel += span;
      v = pd.minVal + rel;
    }
  } else {
    v = std::clamp(v, pd.minVal, pd.maxVal);
  }
  return v;
}

void NativeMoc3Model::EvalBindingWeights(int bindingIdx, std::vector<ActiveKeyWeight>& out) const {
  out.clear();
  if (bindingIdx < 0 || bindingIdx >= static_cast<int>(bindings_.size())) {
    out.push_back({0, 1.0f});
    return;
  }
  const auto& bd = bindings_[static_cast<size_t>(bindingIdx)];
  if (bd.keyTableIndices.empty()) {
    out.push_back({0, 1.0f});
    return;
  }

  out.push_back({0, 1.0f});
  int stride = 1;

  for (int ktIdx : bd.keyTableIndices) {
    if (ktIdx < 0 || ktIdx >= static_cast<int>(keyTables_.size())) continue;
    const auto& kt = keyTables_[static_cast<size_t>(ktIdx)];
    const int kCount = static_cast<int>(kt.keys.size());
    if (kCount <= 0) continue;

    const float val = NormalizedParamValue(kt.ownerParamIdx);

    int i0 = 0, i1 = 0;
    float t = 0.0f;
    if (kCount == 1 || val <= kt.keys.front()) {
      i0 = i1 = 0;
      t = 0.0f;
    } else if (val >= kt.keys.back()) {
      i0 = i1 = kCount - 1;
      t = 0.0f;
    } else {
      for (int j = 0; j + 1 < kCount; ++j) {
        const float k0 = kt.keys[static_cast<size_t>(j)];
        const float k1 = kt.keys[static_cast<size_t>(j + 1)];
        if (val <= k1 || j + 2 == kCount) {
          const float denom = k1 - k0;
          if (denom <= 1e-7f || val <= k0) {
            i0 = i1 = j;
            t = 0.0f;
          } else if (val >= k1) {
            i0 = i1 = j + 1;
            t = 0.0f;
          } else {
            i0 = j;
            i1 = j + 1;
            t = (val - k0) / denom;
          }
          break;
        }
      }
    }

    if (i0 == i1 || t <= 1e-7f) {
      const int add = i0 * stride;
      for (auto& item : out) item.comboIdx += add;
    } else if (t >= 1.0f - 1e-7f) {
      const int add = i1 * stride;
      for (auto& item : out) item.comboIdx += add;
    } else {
      const size_t prevN = out.size();
      out.resize(prevN * 2);
      const float w0 = 1.0f - t;
      const float w1 = t;
      const int add0 = i0 * stride;
      const int add1 = i1 * stride;
      for (size_t idx = 0; idx < prevN; ++idx) {
        const auto base = out[idx];
        out[idx] = {base.comboIdx + add0, base.weight * w0};
        out[prevN + idx] = {base.comboIdx + add1, base.weight * w1};
      }
    }

    stride *= kCount;
  }
}

float NativeMoc3Model::EvalBlendConstraint(int constraintIdx) const {
  if (constraintIdx < 0 || constraintIdx >= static_cast<int>(blendConstraints_.size())) {
    return 1.0f;
  }
  const auto& bc = blendConstraints_[static_cast<size_t>(constraintIdx)];
  const int n = static_cast<int>(bc.keys.size());
  if (n <= 0 || bc.weights.size() != bc.keys.size()) return 1.0f;
  const float val = NormalizedParamValue(bc.paramIdx);
  if (n == 1 || val <= bc.keys.front()) return bc.weights.front();
  if (val >= bc.keys.back()) return bc.weights.back();
  for (int j = 0; j + 1 < n; ++j) {
    const float k0 = bc.keys[static_cast<size_t>(j)];
    const float k1 = bc.keys[static_cast<size_t>(j + 1)];
    if (val <= k1) {
      const float denom = k1 - k0;
      const float t = (denom > 1e-7f) ? std::clamp((val - k0) / denom, 0.0f, 1.0f) : 0.0f;
      return bc.weights[static_cast<size_t>(j)] * (1.0f - t) +
             bc.weights[static_cast<size_t>(j + 1)] * t;
    }
  }
  return bc.weights.back();
}

void NativeMoc3Model::EvalBlendBindingWeights(int bsBindingIdx, std::vector<ActiveKeyWeight>& out) const {
  out.clear();
  if (bsBindingIdx < 0 || bsBindingIdx >= static_cast<int>(blendBindings_.size())) return;
  const auto& bb = blendBindings_[static_cast<size_t>(bsBindingIdx)];
  if (bb.keyBsLen <= 0 || bb.keyTableIdx < 0 ||
      bb.keyTableIdx >= static_cast<int>(blendKeyTables_.size())) {
    return;
  }

  float cFactor = 1.0f;
  for (int cIdx : bb.constraintIndices) {
    cFactor *= EvalBlendConstraint(cIdx);
    if (std::fabs(cFactor) < 1e-7f) return;
  }

  const auto& bkt = blendKeyTables_[static_cast<size_t>(bb.keyTableIdx)];
  const int kCount = static_cast<int>(bkt.keys.size());
  if (kCount <= 0) return;

  const float val = NormalizedParamValue(bkt.ownerParamIdx);
  // Compute piecewise-linear hat weights over bkt.keys[0..kCount-1]
  int i0 = 0, i1 = 0;
  float w0 = 1.0f, w1 = 0.0f;
  if (kCount == 1 || val <= bkt.keys.front()) {
    i0 = 0;
    w0 = 1.0f;
  } else if (val >= bkt.keys.back()) {
    i0 = kCount - 1;
    w0 = 1.0f;
  } else {
    for (int j = 0; j + 1 < kCount; ++j) {
      const float k0 = bkt.keys[static_cast<size_t>(j)];
      const float k1 = bkt.keys[static_cast<size_t>(j + 1)];
      if (val <= k1 || j + 2 == kCount) {
        const float denom = k1 - k0;
        const float t = (denom > 1e-7f) ? std::clamp((val - k0) / denom, 0.0f, 1.0f) : 0.0f;
        i0 = j;
        i1 = j + 1;
        w0 = 1.0f - t;
        w1 = t;
        break;
      }
    }
  }

  // Map key table slot k to delta keyform index (handling both K and K-1 layouts)
  const bool omitsBase = (bb.keyBsLen == kCount - 1) && (bkt.baseKeyIdx >= 0 && bkt.baseKeyIdx < kCount);
  auto emitKey = [&](int keySlot, float weight) {
    if (std::fabs(weight) < 1e-7f) return;
    if (omitsBase) {
      if (keySlot == bkt.baseKeyIdx) return;
      const int mapped = (keySlot > bkt.baseKeyIdx) ? (keySlot - 1) : keySlot;
      if (mapped >= 0 && mapped < bb.keyBsLen) {
        out.push_back({bb.keyBsOff + mapped, weight * cFactor});
      }
    } else {
      if (keySlot == bkt.baseKeyIdx) return;  // base keyform has zero delta
      if (keySlot >= 0 && keySlot < bb.keyBsLen) {
        out.push_back({bb.keyBsOff + keySlot, weight * cFactor});
      }
    }
  };

  emitKey(i0, w0);
  if (i1 != i0) emitKey(i1, w1);
}

Vec2 NativeMoc3Model::EvalWarpWorld(int warpLocalIdx, Vec2 uv) const {
  const auto& w = warps_[static_cast<size_t>(warpLocalIdx)];
  const auto& pts = evalWarps_[static_cast<size_t>(warpLocalIdx)].points;
  const int cols = std::max(1, w.cols);
  const int rows = std::max(1, w.rows);
  const int stride = cols + 1;
  if (static_cast<int>(pts.size()) < (rows + 1) * stride) return uv;

  const float u = uv.X * static_cast<float>(cols);
  const float v = uv.Y * static_cast<float>(rows);

  const int ci = std::clamp(static_cast<int>(std::floor(u)), 0, cols - 1);
  const int ri = std::clamp(static_cast<int>(std::floor(v)), 0, rows - 1);
  const float fu = u - static_cast<float>(ci);
  const float fv = v - static_cast<float>(ri);

  const Vec2& p00 = pts[static_cast<size_t>(ri * stride + ci)];
  const Vec2& p10 = pts[static_cast<size_t>(ri * stride + ci + 1)];
  const Vec2& p01 = pts[static_cast<size_t>((ri + 1) * stride + ci)];
  const Vec2& p11 = pts[static_cast<size_t>((ri + 1) * stride + ci + 1)];

  if (w.quadTransform) {
    // Bilinear quad interpolation (Cubism 3.3+)
    const float bx0 = p00.X + (p10.X - p00.X) * fu;
    const float by0 = p00.Y + (p10.Y - p00.Y) * fu;
    const float bx1 = p01.X + (p11.X - p01.X) * fu;
    const float by1 = p01.Y + (p11.Y - p01.Y) * fu;
    return {bx0 + (bx1 - bx0) * fv, by0 + (by1 - by0) * fv};
  } else {
    // Triangular interpolation (Cubism 3.0 / legacy)
    if (fu + fv <= 1.0f) {
      return {
          p00.X + fu * (p10.X - p00.X) + fv * (p01.X - p00.X),
          p00.Y + fu * (p10.Y - p00.Y) + fv * (p01.Y - p00.Y),
      };
    } else {
      const float au = 1.0f - fu;
      const float av = 1.0f - fv;
      return {
          p11.X + au * (p01.X - p11.X) + av * (p10.X - p11.X),
          p11.Y + au * (p01.Y - p11.Y) + av * (p10.Y - p11.Y),
      };
    }
  }
}

Vec2 NativeMoc3Model::EvalRotationWorld(int rotLocalIdx, Vec2 pt) const {
  const auto& rs = evalRotations_[static_cast<size_t>(rotLocalIdx)];
  float lx = rs.worldReflectX ? -pt.X : pt.X;
  float ly = rs.worldReflectY ? -pt.Y : pt.Y;
  lx *= rs.worldScale;
  ly *= rs.worldScale;
  const float rad = rs.worldAngleDeg * kDegToRad;
  const float c = std::cos(rad);
  const float s = std::sin(rad);
  return {
      rs.worldOrigin.X + (lx * c - ly * s),
      rs.worldOrigin.Y + (lx * s + ly * c),
  };
}

Vec2 NativeMoc3Model::TransformPointByDirectParent(int parentDeformerIdx, Vec2 pt) const {
  if (parentDeformerIdx < 0 || parentDeformerIdx >= static_cast<int>(deformers_.size())) {
    return pt;
  }
  const auto& df = deformers_[static_cast<size_t>(parentDeformerIdx)];
  if (df.type == 0) {
    if (df.localIdx >= 0 && df.localIdx < static_cast<int>(warps_.size())) {
      return EvalWarpWorld(df.localIdx, pt);
    }
  } else {
    if (df.localIdx >= 0 && df.localIdx < static_cast<int>(evalRotations_.size())) {
      return EvalRotationWorld(df.localIdx, pt);
    }
  }
  return pt;
}

int NativeMoc3Model::FindNearestRotationAncestor(int deformerIdx) const {
  int cur = deformerIdx;
  int guard = 0;
  while (cur >= 0 && cur < static_cast<int>(deformers_.size()) && guard++ < 64) {
    const auto& df = deformers_[static_cast<size_t>(cur)];
    if (df.type != 0 && df.localIdx >= 0 && df.localIdx < static_cast<int>(evalRotations_.size())) {
      return df.localIdx;
    }
    cur = df.parentDeformerIdx;
  }
  return -1;
}

void NativeMoc3Model::ResetDynamicFlags() {
  // No latched change flags needed for offline extraction; Update() recomputes kDynIsVisible.
}

void NativeMoc3Model::Update() {
  std::vector<ActiveKeyWeight> weights;
  std::vector<ActiveKeyWeight> bsWeights;
  weights.reserve(32);
  bsWeights.reserve(8);

  // 1. Propagate Part opacities down hierarchy (topological order)
  for (int p : partTopoOrder_) {
    const auto& pt = parts_[static_cast<size_t>(p)];
    float op = std::clamp(partOpacities_[static_cast<size_t>(p)], 0.0f, 1.0f);
    if (pt.parentPartIdx >= 0 && pt.parentPartIdx < static_cast<int>(parts_.size())) {
      op *= partEffectiveOpacities_[static_cast<size_t>(pt.parentPartIdx)];
    }
    partEffectiveOpacities_[static_cast<size_t>(p)] = op;
  }

  // 2. Evaluate all Deformers in topological order (parents before children)
  for (int d : deformerTopoOrder_) {
    const auto& df = deformers_[static_cast<size_t>(d)];

    float localOp = 1.0f;
    ColorRgb localMul{1.0f, 1.0f, 1.0f};
    ColorRgb localScr{0.0f, 0.0f, 0.0f};

    if (df.type == 0) {
      // Warp Deformer
      if (df.localIdx >= 0 && df.localIdx < static_cast<int>(warps_.size())) {
        const auto& w = warps_[static_cast<size_t>(df.localIdx)];
        auto& ew = evalWarps_[static_cast<size_t>(df.localIdx)];
        const int ptCount = static_cast<int>(ew.points.size());

        EvalBindingWeights(w.bindingIdx, weights);
        localOp = 0.0f;
        localMul = {0.0f, 0.0f, 0.0f};
        localScr = {0.0f, 0.0f, 0.0f};
        for (int p = 0; p < ptCount; ++p) ew.points[static_cast<size_t>(p)] = {0.0f, 0.0f};

        for (const auto& kw : weights) {
          const int ki = w.keyformOff + kw.comboIdx;
          if (ki < 0 || ki >= static_cast<int>(warpKeyforms_.size())) continue;
          const auto& kf = warpKeyforms_[static_cast<size_t>(ki)];
          localOp += kf.opacity * kw.weight;
          localMul.r += kf.mul.r * kw.weight;
          localMul.g += kf.mul.g * kw.weight;
          localMul.b += kf.mul.b * kw.weight;
          localScr.r += kf.scr.r * kw.weight;
          localScr.g += kf.scr.g * kw.weight;
          localScr.b += kf.scr.b * kw.weight;
          if (kf.posOff >= 0 && kf.posOff + ptCount * 2 <= static_cast<int>(keyPosXY_.size())) {
            const float* src = keyPosXY_.data() + kf.posOff;
            for (int p = 0; p < ptCount; ++p) {
              ew.points[static_cast<size_t>(p)].X += src[p * 2] * kw.weight;
              ew.points[static_cast<size_t>(p)].Y += src[p * 2 + 1] * kw.weight;
            }
          }
        }

        // Apply Warp BlendShape deltas
        for (int bsIdx : w.bsBindingIndices) {
          EvalBlendBindingWeights(bsIdx, bsWeights);
          for (const auto& bkw : bsWeights) {
            const int ki = bkw.comboIdx;
            if (ki < 0 || ki >= static_cast<int>(warpKeyforms_.size())) continue;
            const auto& kf = warpKeyforms_[static_cast<size_t>(ki)];
            localOp += kf.opacity * bkw.weight;
            if (kf.hasBsMul) {
              localMul.r += kf.mul.r * bkw.weight;
              localMul.g += kf.mul.g * bkw.weight;
              localMul.b += kf.mul.b * bkw.weight;
            }
            if (kf.hasBsScr) {
              localScr.r += kf.scr.r * bkw.weight;
              localScr.g += kf.scr.g * bkw.weight;
              localScr.b += kf.scr.b * bkw.weight;
            }
            if (kf.posOff >= 0 && kf.posOff + ptCount * 2 <= static_cast<int>(keyPosXY_.size())) {
              const float* src = keyPosXY_.data() + kf.posOff;
              for (int p = 0; p < ptCount; ++p) {
                ew.points[static_cast<size_t>(p)].X += src[p * 2] * bkw.weight;
                ew.points[static_cast<size_t>(p)].Y += src[p * 2 + 1] * bkw.weight;
              }
            }
          }
        }

        // Bake Warp's control points into world space through its direct parent (matching Cubism Core!)
        if (df.parentDeformerIdx >= 0) {
          for (int p = 0; p < ptCount; ++p) {
            ew.points[static_cast<size_t>(p)] =
                TransformPointByDirectParent(df.parentDeformerIdx, ew.points[static_cast<size_t>(p)]);
          }
        }

        ew.localOpacity = std::clamp(localOp, 0.0f, 1.0f);
        ew.localMul = {std::clamp(localMul.r, 0.0f, 1.0f), std::clamp(localMul.g, 0.0f, 1.0f),
                       std::clamp(localMul.b, 0.0f, 1.0f)};
        ew.localScr = {std::clamp(localScr.r, 0.0f, 1.0f), std::clamp(localScr.g, 0.0f, 1.0f),
                       std::clamp(localScr.b, 0.0f, 1.0f)};
        localOp = ew.localOpacity;
        localMul = ew.localMul;
        localScr = ew.localScr;
      }
    } else {
      // Rotation Deformer
      if (df.localIdx >= 0 && df.localIdx < static_cast<int>(rotations_.size())) {
        const auto& rot = rotations_[static_cast<size_t>(df.localIdx)];
        auto& er = evalRotations_[static_cast<size_t>(df.localIdx)];

        EvalBindingWeights(rot.bindingIdx, weights);
        localOp = 0.0f;
        float angle = 0.0f;
        float ox = 0.0f, oy = 0.0f;
        float scale = 0.0f;
        float refXAcc = 0.0f, refYAcc = 0.0f;
        localMul = {0.0f, 0.0f, 0.0f};
        localScr = {0.0f, 0.0f, 0.0f};

        for (const auto& kw : weights) {
          const int ki = rot.keyformOff + kw.comboIdx;
          if (ki < 0 || ki >= static_cast<int>(rotationKeyforms_.size())) continue;
          const auto& kf = rotationKeyforms_[static_cast<size_t>(ki)];
          localOp += kf.opacity * kw.weight;
          angle += kf.angle * kw.weight;
          ox += kf.originX * kw.weight;
          oy += kf.originY * kw.weight;
          scale += kf.scale * kw.weight;
          if (kf.reflectX) refXAcc += kw.weight;
          if (kf.reflectY) refYAcc += kw.weight;
          localMul.r += kf.mul.r * kw.weight;
          localMul.g += kf.mul.g * kw.weight;
          localMul.b += kf.mul.b * kw.weight;
          localScr.r += kf.scr.r * kw.weight;
          localScr.g += kf.scr.g * kw.weight;
          localScr.b += kf.scr.b * kw.weight;
        }

        // Apply Rotation BlendShape deltas (v5+)
        for (int bsIdx : rot.bsBindingIndices) {
          EvalBlendBindingWeights(bsIdx, bsWeights);
          for (const auto& bkw : bsWeights) {
            const int ki = bkw.comboIdx;
            if (ki < 0 || ki >= static_cast<int>(rotationKeyforms_.size())) continue;
            const auto& kf = rotationKeyforms_[static_cast<size_t>(ki)];
            localOp += kf.opacity * bkw.weight;
            angle += kf.angle * bkw.weight;
            ox += kf.originX * bkw.weight;
            oy += kf.originY * bkw.weight;
            scale += kf.scale * bkw.weight;
            if (kf.hasBsMul) {
              localMul.r += kf.mul.r * bkw.weight;
              localMul.g += kf.mul.g * bkw.weight;
              localMul.b += kf.mul.b * bkw.weight;
            }
            if (kf.hasBsScr) {
              localScr.r += kf.scr.r * bkw.weight;
              localScr.g += kf.scr.g * bkw.weight;
              localScr.b += kf.scr.b * bkw.weight;
            }
          }
        }

        const bool localRefX = refXAcc >= 0.5f;
        const bool localRefY = refYAcc >= 0.5f;

        // Compute world similarity transform of this Rotation Deformer (in native .moc3 Y-down space)
        const int pDef = df.parentDeformerIdx;
        const float totalLocalAngle = rot.baseAngle + angle;
        if (pDef < 0 || pDef >= static_cast<int>(deformers_.size())) {
          // Root Rotation Deformer: rot.scale already bakes 1/ppu in .moc3!
          er.worldOrigin = {ox, oy};
          er.worldAngleDeg = totalLocalAngle;
          er.worldScale = scale;
          er.worldReflectX = localRefX;
          er.worldReflectY = localRefY;
        } else {
          const auto& pdf = deformers_[static_cast<size_t>(pDef)];
          if (pdf.type != 0 && pdf.localIdx >= 0 &&
              pdf.localIdx < static_cast<int>(evalRotations_.size())) {
            // Direct child of another Rotation Deformer
            const auto& prs = evalRotations_[static_cast<size_t>(pdf.localIdx)];
            er.worldOrigin = TransformPointByDirectParent(pDef, {ox, oy});
            const bool parentFlipped = (prs.worldReflectX != prs.worldReflectY);
            const float deltaAng = parentFlipped ? -totalLocalAngle : totalLocalAngle;
            er.worldAngleDeg = prs.worldAngleDeg + deltaAng;
            er.worldScale = prs.worldScale * scale;
            er.worldReflectX = prs.worldReflectX ^ localRefX;
            er.worldReflectY = prs.worldReflectY ^ localRefY;
          } else {
            // Child of a Warp Deformer: map origin & central-difference vertical probe through parent Warp's world grid
            er.worldOrigin = TransformPointByDirectParent(pDef, {ox, oy});
            constexpr float kEps = 1e-4f;
            const Vec2 pPrev = TransformPointByDirectParent(pDef, {ox, oy - kEps});
            const Vec2 pNext = TransformPointByDirectParent(pDef, {ox, oy + kEps});
            const float dx = pNext.X - pPrev.X;
            const float dy = pNext.Y - pPrev.Y;
            float warpAngleDeg = 0.0f;
            if (dx * dx + dy * dy > 1e-16f) {
              // In Y-down space, (0, +1) rotated CW by theta is (-sin(theta), cos(theta)) -> theta = atan2(-dx, dy)
              warpAngleDeg = std::atan2(-dx, dy) * kRadToDeg;
            }
            const int ancRot = FindNearestRotationAncestor(pDef);
            float inheritedScale = 1.0f;
            bool ancRefX = false;
            bool ancRefY = false;
            if (ancRot >= 0) {
              inheritedScale = evalRotations_[static_cast<size_t>(ancRot)].worldScale;
              ancRefX = evalRotations_[static_cast<size_t>(ancRot)].worldReflectX;
              ancRefY = evalRotations_[static_cast<size_t>(ancRot)].worldReflectY;
            }
            const bool ancFlipped = (ancRefX != ancRefY);
            const float signedLocal = ancFlipped ? -totalLocalAngle : totalLocalAngle;
            er.worldAngleDeg = warpAngleDeg + signedLocal;
            er.worldScale = inheritedScale * scale;
            er.worldReflectX = ancRefX ^ localRefX;
            er.worldReflectY = ancRefY ^ localRefY;
          }
        }

        er.localOpacity = std::clamp(localOp, 0.0f, 1.0f);
        er.localMul = {std::clamp(localMul.r, 0.0f, 1.0f), std::clamp(localMul.g, 0.0f, 1.0f),
                       std::clamp(localMul.b, 0.0f, 1.0f)};
        er.localScr = {std::clamp(localScr.r, 0.0f, 1.0f), std::clamp(localScr.g, 0.0f, 1.0f),
                       std::clamp(localScr.b, 0.0f, 1.0f)};
        localOp = er.localOpacity;
        localMul = er.localMul;
        localScr = er.localScr;
      }
    }

    // Propagate effective opacity & multiply/screen colors down deformer hierarchy
    float effOp = localOp;
    ColorRgb effMul = localMul;
    ColorRgb effScr = localScr;
    if (df.parentDeformerIdx >= 0 && df.parentDeformerIdx < static_cast<int>(deformers_.size())) {
      const size_t pIdx = static_cast<size_t>(df.parentDeformerIdx);
      effOp *= deformerEffectiveOpacities_[pIdx];
      effMul.r *= deformerEffectiveMul_[pIdx].r;
      effMul.g *= deformerEffectiveMul_[pIdx].g;
      effMul.b *= deformerEffectiveMul_[pIdx].b;
      effScr.r = effScr.r + deformerEffectiveScr_[pIdx].r - effScr.r * deformerEffectiveScr_[pIdx].r;
      effScr.g = effScr.g + deformerEffectiveScr_[pIdx].g - effScr.g * deformerEffectiveScr_[pIdx].g;
      effScr.b = effScr.b + deformerEffectiveScr_[pIdx].b - effScr.b * deformerEffectiveScr_[pIdx].b;
    }
    deformerEffectiveOpacities_[static_cast<size_t>(d)] = std::clamp(effOp, 0.0f, 1.0f);
    deformerEffectiveMul_[static_cast<size_t>(d)] = effMul;
    deformerEffectiveScr_[static_cast<size_t>(d)] = effScr;
  }

  // 3. Evaluate all ArtMeshes (keyforms + BlendShapes + parent deformer transform + opacity + colors + drawOrder)
  const int nMeshes = static_cast<int>(meshes_.size());
  std::vector<Vec2> localVerts;

  for (int m = 0; m < nMeshes; ++m) {
    const auto& am = meshes_[static_cast<size_t>(m)];
    const int vc = am.vertexCount;
    localVerts.assign(static_cast<size_t>(std::max(0, vc)), {0.0f, 0.0f});

    EvalBindingWeights(am.bindingIdx, weights);
    float opacity = 0.0f;
    double drawOrder = 0.0;
    ColorRgb mul{0.0f, 0.0f, 0.0f};
    ColorRgb scr{0.0f, 0.0f, 0.0f};

    for (const auto& kw : weights) {
      const int ki = am.keyformOff + kw.comboIdx;
      if (ki < 0 || ki >= static_cast<int>(meshKeyforms_.size())) continue;
      const auto& kf = meshKeyforms_[static_cast<size_t>(ki)];
      opacity += kf.opacity * kw.weight;
      drawOrder += static_cast<double>(kf.drawOrder) * static_cast<double>(kw.weight);
      mul.r += kf.mul.r * kw.weight;
      mul.g += kf.mul.g * kw.weight;
      mul.b += kf.mul.b * kw.weight;
      scr.r += kf.scr.r * kw.weight;
      scr.g += kf.scr.g * kw.weight;
      scr.b += kf.scr.b * kw.weight;
      if (kf.posOff >= 0 && kf.posOff + vc * 2 <= static_cast<int>(keyPosXY_.size())) {
        const float* src = keyPosXY_.data() + kf.posOff;
        for (int v = 0; v < vc; ++v) {
          localVerts[static_cast<size_t>(v)].X += src[v * 2] * kw.weight;
          localVerts[static_cast<size_t>(v)].Y += src[v * 2 + 1] * kw.weight;
        }
      }
    }

    // Apply ArtMesh BlendShape deltas
    for (int bsIdx : am.bsBindingIndices) {
      EvalBlendBindingWeights(bsIdx, bsWeights);
      for (const auto& bkw : bsWeights) {
        const int ki = bkw.comboIdx;
        if (ki < 0 || ki >= static_cast<int>(meshKeyforms_.size())) continue;
        const auto& kf = meshKeyforms_[static_cast<size_t>(ki)];
        opacity += kf.opacity * bkw.weight;
        drawOrder += static_cast<double>(kf.drawOrder) * static_cast<double>(bkw.weight);
        if (kf.hasBsMul) {
          mul.r += kf.mul.r * bkw.weight;
          mul.g += kf.mul.g * bkw.weight;
          mul.b += kf.mul.b * bkw.weight;
        }
        if (kf.hasBsScr) {
          scr.r += kf.scr.r * bkw.weight;
          scr.g += kf.scr.g * bkw.weight;
          scr.b += kf.scr.b * bkw.weight;
        }
        if (kf.posOff >= 0 && kf.posOff + vc * 2 <= static_cast<int>(keyPosXY_.size())) {
          const float* src = keyPosXY_.data() + kf.posOff;
          for (int v = 0; v < vc; ++v) {
            localVerts[static_cast<size_t>(v)].X += src[v * 2] * bkw.weight;
            localVerts[static_cast<size_t>(v)].Y += src[v * 2 + 1] * bkw.weight;
          }
        }
      }
    }

    opacity = std::clamp(opacity, 0.0f, 1.0f);
    mul = {std::clamp(mul.r, 0.0f, 1.0f), std::clamp(mul.g, 0.0f, 1.0f),
           std::clamp(mul.b, 0.0f, 1.0f)};
    scr = {std::clamp(scr.r, 0.0f, 1.0f), std::clamp(scr.g, 0.0f, 1.0f),
           std::clamp(scr.b, 0.0f, 1.0f)};

    // Transform vertices through direct parent deformer into world model-unit space (O(1)!)
    auto& worldVerts = meshWorldPositions_[static_cast<size_t>(m)];
    for (int v = 0; v < vc; ++v) {
      worldVerts[static_cast<size_t>(v)] =
          TransformPointByDirectParent(am.parentDeformerIdx, localVerts[static_cast<size_t>(v)]);
    }

    // Accumulate parent deformer & parent part opacity and colors
    if (am.parentDeformerIdx >= 0 && am.parentDeformerIdx < static_cast<int>(deformers_.size())) {
      const size_t dIdx = static_cast<size_t>(am.parentDeformerIdx);
      opacity *= deformerEffectiveOpacities_[dIdx];
      mul.r *= deformerEffectiveMul_[dIdx].r;
      mul.g *= deformerEffectiveMul_[dIdx].g;
      mul.b *= deformerEffectiveMul_[dIdx].b;
      scr.r = scr.r + deformerEffectiveScr_[dIdx].r - scr.r * deformerEffectiveScr_[dIdx].r;
      scr.g = scr.g + deformerEffectiveScr_[dIdx].g - scr.g * deformerEffectiveScr_[dIdx].g;
      scr.b = scr.b + deformerEffectiveScr_[dIdx].b - scr.b * deformerEffectiveScr_[dIdx].b;
    }
    if (am.parentPartIdx >= 0 && am.parentPartIdx < static_cast<int>(parts_.size())) {
      opacity *= partEffectiveOpacities_[static_cast<size_t>(am.parentPartIdx)];
    }

    opacity = std::clamp(opacity, 0.0f, 1.0f);
    meshOpacities_[static_cast<size_t>(m)] = opacity;
    // Use std::lround (matching Cubism Core) — truncating 499.99997f to 499 caused equal-drawOrder
    // meshes to randomly teleport behind the entire character on IEEE-754 1-ULP weight rounding!
    meshDrawOrders_[static_cast<size_t>(m)] =
        std::clamp(static_cast<int>(std::lround(drawOrder)), 0, 1000);
    meshDynamicFlags_[static_cast<size_t>(m)] = (am.visible && opacity > 0.0f) ? kDynIsVisible : 0;
    meshMulColors_[static_cast<size_t>(m)] = {mul.r, mul.g, mul.b, 1.0f};
    meshScrColors_[static_cast<size_t>(m)] = {scr.r, scr.g, scr.b, 0.0f};
  }

  // 4. Apply Glue vertex stitching between linked ArtMeshes
  // In Cubism Glue, weightA is mesh A's anchor weight and weightB is mesh B's anchor weight
  // (e.g. wA=0, wB=1 snaps mesh A's vertex onto mesh B while keeping mesh B fixed).
  // Therefore the weighted target is mid = pA * nA + pB * nB, and both vertices pull toward mid by intensity.
  for (const auto& gl : glues_) {
    if (gl.meshIdxA < 0 || gl.meshIdxA >= nMeshes || gl.meshIdxB < 0 || gl.meshIdxB >= nMeshes) {
      continue;
    }
    float intensity = 0.0f;
    if (gl.keyLen > 0) {
      EvalBindingWeights(gl.bindingIdx, weights);
      for (const auto& kw : weights) {
        const int ki = gl.keyformOff + kw.comboIdx;
        if (ki >= 0 && ki < static_cast<int>(glueKeyIntensities_.size())) {
          intensity += glueKeyIntensities_[static_cast<size_t>(ki)] * kw.weight;
        }
      }
    } else {
      intensity = 1.0f;
    }
    for (int bsIdx : gl.bsBindingIndices) {
      EvalBlendBindingWeights(bsIdx, bsWeights);
      for (const auto& bkw : bsWeights) {
        const int ki = bkw.comboIdx;
        if (ki >= 0 && ki < static_cast<int>(glueKeyIntensities_.size())) {
          intensity += glueKeyIntensities_[static_cast<size_t>(ki)] * bkw.weight;
        }
      }
    }
    intensity = std::clamp(intensity, 0.0f, 1.0f);
    if (intensity <= 1e-6f) continue;

    auto& vertsA = meshWorldPositions_[static_cast<size_t>(gl.meshIdxA)];
    auto& vertsB = meshWorldPositions_[static_cast<size_t>(gl.meshIdxB)];
    for (const auto& gp : gl.pairs) {
      if (gp.posA >= vertsA.size() || gp.posB >= vertsB.size()) continue;
      const Vec2 pA = vertsA[gp.posA];
      const Vec2 pB = vertsB[gp.posB];
      const float wSum = gp.weightA + gp.weightB;
      const float nA = (wSum > 1e-6f) ? (gp.weightA / wSum) : 0.5f;
      const float nB = (wSum > 1e-6f) ? (gp.weightB / wSum) : 0.5f;
      const Vec2 mid{pA.X * nA + pB.X * nB, pA.Y * nA + pB.Y * nB};
      vertsA[gp.posA] = {pA.X + (mid.X - pA.X) * intensity, pA.Y + (mid.Y - pA.Y) * intensity};
      vertsB[gp.posB] = {pB.X + (mid.X - pB.X) * intensity, pB.Y + (mid.Y - pB.Y) * intensity};
    }
  }

  // 5. Convert world positions to Cubism Core OpenGL Y-up output space when (canvasFlag & 1) == 0
  if ((canvasFlag_ & 1) == 0) {
    for (int m = 0; m < nMeshes; ++m) {
      for (auto& pt : meshWorldPositions_[static_cast<size_t>(m)]) {
        pt.Y = -pt.Y;
      }
    }
  }

  // 6. Compute renderOrders (0..nMeshes-1 dense rank sorted by drawOrder asc, tie-broken by DRAW_GROUP canonical rank)
  std::vector<int> order(static_cast<size_t>(nMeshes));
  std::iota(order.begin(), order.end(), 0);
  std::sort(order.begin(), order.end(), [&](int a, int b) {
    const int da = meshDrawOrders_[static_cast<size_t>(a)];
    const int db = meshDrawOrders_[static_cast<size_t>(b)];
    if (da != db) return da < db;
    return meshTieBreakRank_[static_cast<size_t>(a)] < meshTieBreakRank_[static_cast<size_t>(b)];
  });
  for (int rank = 0; rank < nMeshes; ++rank) {
    meshRenderOrders_[static_cast<size_t>(order[static_cast<size_t>(rank)])] = rank;
  }
}

}  // namespace moc3_native
