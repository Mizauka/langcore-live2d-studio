#include "langrig_engine.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <numeric>

namespace langrig {

namespace {

using Microsoft::WRL::ComPtr;

LayerBlendMode MapMoc3BlendMode(uint8_t constantFlags, int extBlend) {
  // Cubism v6 extended blend modes (if present)
  if (extBlend >= 0) {
    switch (extBlend) {
      case 0: return LayerBlendMode::Normal;
      case 1: return LayerBlendMode::LinearDodge;
      case 2: return LayerBlendMode::Multiply;
      case 3: return LayerBlendMode::ColorBurn;
      case 4: return LayerBlendMode::LinearBurn;
      case 5: return LayerBlendMode::ColorDodge;
      case 6: return LayerBlendMode::LinearDodge;
      case 7: return LayerBlendMode::Darken;
      case 8: return LayerBlendMode::Lighten;
      case 9: return LayerBlendMode::Screen;
      case 10: return LayerBlendMode::Overlay;
      case 11: return LayerBlendMode::SoftLight;
      case 12: return LayerBlendMode::HardLight;
      case 13: return LayerBlendMode::Difference;
      case 14: return LayerBlendMode::Exclusion;
      case 15: return LayerBlendMode::Subtract;
      default: break;
    }
  }
  if ((constantFlags & moc3_native::kFlagBlendAdditive) != 0) {
    return LayerBlendMode::LinearDodge;
  }
  if ((constantFlags & moc3_native::kFlagBlendMultiplicative) != 0) {
    return LayerBlendMode::Multiply;
  }
  return LayerBlendMode::Normal;
}

}  // namespace

void LangRigEngine::ReleaseMoc3Runtime() {
  moc3Active_ = false;
  moc3Model_.reset();
  moc3Physics_.Clear();
  moc3Motion_.Clear();
  moc3IdleMotion_.Clear();
  moc3IdleMotionId_.clear();
  moc3DefaultUiParams_ = ParamValues();
  moc3BasePartOpacities_.clear();
  moc3PoseGroups_.clear();
  moc3RestingParams_.clear();
  activeExpressions_.clear();
  moc3Textures_.clear();
  moc3Drawables_.clear();
  moc3SortedDrawables_.clear();
  moc3ParamIdToIdx_.clear();
  uiCustomParams_.clear();
  activeExprCustomParams_.clear();
  currentMoc3Path_.clear();
  currentMoc3PhysicsPath_.clear();
  currentMoc3TexturePaths_.clear();
  moc3RawOriginX_ = 0.0f;
  moc3RawOriginY_ = 0.0f;
  moc3RawPpu_ = 1.0f;
  moc3CanvasScale_ = 1.0f;
  moc3LastEvalDt_ = 0.0f;
}

bool LangRigEngine::LoadMoc3Runtime(
    const RigManifest& nextManifest,
    const std::filesystem::path& baseDir,
    std::string* outError) {
  std::error_code ec;
  const auto moc3Path = baseDir / std::filesystem::u8path(nextManifest.moc3Runtime.moc3);
  if (!std::filesystem::is_regular_file(moc3Path, ec)) {
    if (outError) *outError = "MOC3_FILE_NOT_FOUND: " + nextManifest.moc3Runtime.moc3;
    return false;
  }

  std::ifstream mfs(moc3Path, std::ios::binary | std::ios::ate);
  if (!mfs) {
    if (outError) *outError = "MOC3_OPEN_FAILED";
    return false;
  }
  const auto fileSize = mfs.tellg();
  if (fileSize < 64) {
    if (outError) *outError = "MOC3_FILE_TOO_SMALL";
    return false;
  }
  std::vector<uint8_t> mocBytes(static_cast<size_t>(fileSize));
  mfs.seekg(0, std::ios::beg);
  mfs.read(reinterpret_cast<char*>(mocBytes.data()), fileSize);
  if (!mfs) {
    if (outError) *outError = "MOC3_READ_FAILED";
    return false;
  }

  auto model = std::make_unique<moc3_native::NativeMoc3Model>();
  std::string parseErr;
  if (!model->LoadFromMemory(mocBytes.data(), mocBytes.size(), parseErr)) {
    if (outError) *outError = "MOC3_PARSE_FAILED: " + parseErr;
    return false;
  }

  // Decode & upload atlas textures
  std::vector<qitide::LoadedTextureD3D11> textures;
  std::vector<std::filesystem::path> texPaths;
  textures.reserve(nextManifest.moc3Runtime.textures.size());
  texPaths.reserve(nextManifest.moc3Runtime.textures.size());
  uint64_t totalVram = 0;
  for (const auto& relTex : nextManifest.moc3Runtime.textures) {
    const auto texPath = baseDir / std::filesystem::u8path(relTex);
    qitide::DecodedPremulImage decoded;
    if (!qitide::DecodePremultipliedImageWic(
            nullptr, texPath, viewCfg_.maxTextureSize, false, decoded)) {
      if (outError) *outError = "MOC3_TEXTURE_DECODE_FAILED: " + relTex;
      return false;
    }
    qitide::LoadedTextureD3D11 gpuTex;
    if (!qitide::UploadPremultipliedTextureD3D11(device_, context_, decoded, gpuTex)) {
      if (outError) *outError = "MOC3_TEXTURE_UPLOAD_FAILED: " + relTex;
      return false;
    }
    totalVram += (static_cast<uint64_t>(gpuTex.width) * gpuTex.height * 4ull * 4ull) / 3ull;
    textures.push_back(std::move(gpuTex));
    texPaths.push_back(texPath);
  }
  if (textures.empty()) {
    if (outError) *outError = "MOC3_NO_TEXTURES";
    return false;
  }

  // Canvas coordinate mapping: preserve exact aspect ratio into manifest canvas
  moc3_native::Vec2 rawSize{}, rawOrigin{};
  float rawPpu = 1.0f;
  model->ReadCanvasInfo(rawSize, rawOrigin, rawPpu);
  const float rawW = std::max(1.0f, rawSize.X);
  const float rawH = std::max(1.0f, rawSize.Y);
  const float targetH = (nextManifest.canvasHeight > 16.0f) ? nextManifest.canvasHeight : rawH;
  const float scale = targetH / rawH;

  // Build static UVs, triangle indices, wireframe edges, and drawable bindings
  const int drawableCount = model->GetDrawableCount();
  std::vector<Moc3DrawableBinding> drawables;
  drawables.reserve(static_cast<size_t>(drawableCount));
  std::vector<float> allUvs;
  std::vector<uint32_t> allIndices;
  std::vector<uint32_t> allWireIndices;
  uint32_t runningVerts = 0;

  for (int m = 0; m < drawableCount; ++m) {
    Moc3DrawableBinding db;
    db.drawableIndex = m;
    db.textureIndex = model->GetDrawableTextureIndex(m);
    db.constantFlags = model->GetDrawableConstantFlag(m);
    db.extendedBlendMode = model->GetDrawableBlendMode(m);
    db.baseVertex = runningVerts;
    db.startIndex = static_cast<UINT>(allIndices.size());

    const int vCount = model->GetDrawableVertexCount(m);
    const int iCount = model->GetDrawableIndexCount(m);
    db.vertexCount = static_cast<uint32_t>(std::max(0, vCount));
    db.indexCount = static_cast<UINT>(std::max(0, iCount));

    const auto* uvs = model->GetDrawableVertexUvs(m);
    if (vCount > 0 && uvs) {
      allUvs.reserve(allUvs.size() + static_cast<size_t>(vCount) * 2);
      for (int v = 0; v < vCount; ++v) {
        allUvs.push_back(uvs[v].X);
        // NativeMoc3Model exposes OpenGL bottom-up V; D3D11 uses top-down V
        allUvs.push_back(1.0f - uvs[v].Y);
      }
      runningVerts += static_cast<uint32_t>(vCount);
    }

    const auto* indices = model->GetDrawableIndices(m);
    if (iCount > 0 && indices) {
      allIndices.reserve(allIndices.size() + static_cast<size_t>(iCount));
      for (int k = 0; k < iCount; ++k) {
        allIndices.push_back(static_cast<uint32_t>(indices[k]));
      }
      for (int k = 0; k + 2 < iCount; k += 3) {
        const uint32_t a = db.baseVertex + static_cast<uint32_t>(indices[k + 0]);
        const uint32_t b = db.baseVertex + static_cast<uint32_t>(indices[k + 1]);
        const uint32_t c = db.baseVertex + static_cast<uint32_t>(indices[k + 2]);
        allWireIndices.push_back(a); allWireIndices.push_back(b);
        allWireIndices.push_back(b); allWireIndices.push_back(c);
        allWireIndices.push_back(c); allWireIndices.push_back(a);
      }
    }

    const int maskCount = model->GetDrawableMaskCount(m);
    const int* masks = model->GetDrawableMasks(m);
    if (maskCount > 0 && masks) {
      db.maskIndices.assign(masks, masks + maskCount);
    }

    drawables.push_back(std::move(db));
  }

  if (runningVerts == 0 || allIndices.empty()) {
    if (outError) *outError = "MOC3_EMPTY_GEOMETRY";
    return false;
  }

  // Create unified GPU buffers
  D3D11_BUFFER_DESC posDesc = {};
  posDesc.ByteWidth = runningVerts * 2 * sizeof(float);
  posDesc.Usage = D3D11_USAGE_DYNAMIC;
  posDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
  posDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
  ComPtr<ID3D11Buffer> posBuf;
  if (FAILED(device_->CreateBuffer(&posDesc, nullptr, &posBuf))) {
    if (outError) *outError = "MOC3_POS_VB_CREATE_FAILED";
    return false;
  }

  D3D11_BUFFER_DESC uvDesc = {};
  uvDesc.ByteWidth = static_cast<UINT>(allUvs.size() * sizeof(float));
  uvDesc.Usage = D3D11_USAGE_IMMUTABLE;
  uvDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
  D3D11_SUBRESOURCE_DATA uvInit = {allUvs.data(), 0, 0};
  ComPtr<ID3D11Buffer> uvBuf;
  if (FAILED(device_->CreateBuffer(&uvDesc, &uvInit, &uvBuf))) {
    if (outError) *outError = "MOC3_UV_VB_CREATE_FAILED";
    return false;
  }

  D3D11_BUFFER_DESC idxDesc = {};
  idxDesc.ByteWidth = static_cast<UINT>(allIndices.size() * sizeof(uint32_t));
  idxDesc.Usage = D3D11_USAGE_IMMUTABLE;
  idxDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
  D3D11_SUBRESOURCE_DATA idxInit = {allIndices.data(), 0, 0};
  ComPtr<ID3D11Buffer> idxBuf;
  if (FAILED(device_->CreateBuffer(&idxDesc, &idxInit, &idxBuf))) {
    if (outError) *outError = "MOC3_IB_CREATE_FAILED";
    return false;
  }

  ComPtr<ID3D11Buffer> wireBuf;
  if (!allWireIndices.empty()) {
    D3D11_BUFFER_DESC wDesc = {};
    wDesc.ByteWidth = static_cast<UINT>(allWireIndices.size() * sizeof(uint32_t));
    wDesc.Usage = D3D11_USAGE_IMMUTABLE;
    wDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA wInit = {allWireIndices.data(), 0, 0};
    device_->CreateBuffer(&wDesc, &wInit, &wireBuf);
  }

  // Commit state cleanly
  ReleaseParts();
  manifest_ = nextManifest;
  manifest_.canvasWidth = rawW * scale;
  manifest_.canvasHeight = rawH * scale;
  moc3RawOriginX_ = rawOrigin.X;
  moc3RawOriginY_ = rawOrigin.Y;
  moc3RawPpu_ = rawPpu;
  moc3CanvasScale_ = scale;

  moc3Model_ = std::move(model);
  moc3Textures_ = std::move(textures);
  moc3Drawables_ = std::move(drawables);
  moc3SortedDrawables_.resize(static_cast<size_t>(drawableCount));
  std::iota(moc3SortedDrawables_.begin(), moc3SortedDrawables_.end(), 0);

  currentMoc3Path_ = std::filesystem::weakly_canonical(moc3Path, ec);
  if (ec) currentMoc3Path_ = moc3Path;
  currentMoc3TexturePaths_ = std::move(texPaths);
  currentMoc3PhysicsPath_.clear();
  if (!manifest_.moc3Runtime.physics3.empty()) {
    const auto physPath = baseDir / std::filesystem::u8path(manifest_.moc3Runtime.physics3);
    if (moc3Physics_.LoadFromFile(physPath, *moc3Model_)) {
      currentMoc3PhysicsPath_ = physPath;
      if (manifest_.moc3Runtime.physicsFps >= 15.0f) {
        moc3Physics_.SetOverrideFps(manifest_.moc3Runtime.physicsFps);
      }
    }
  }

  // Register bundled .motion3.json clips BEFORE resting-pose discovery so we can inspect Idle PartOpacity & limb defaults
  {
    std::vector<Moc3MotionMeta> metas;
    metas.reserve(manifest_.moc3Runtime.motions.size());
    for (const auto& ms : manifest_.moc3Runtime.motions) {
      Moc3MotionMeta m;
      m.id = ms.id;
      m.name = ms.name;
      m.group = ms.group;
      m.file = ms.file;
      m.duration = ms.duration;
      m.fps = ms.fps;
      m.loop = ms.loop;
      m.fadeInSec = ms.fadeInSec;
      m.fadeOutSec = ms.fadeOutSec;
      metas.push_back(std::move(m));
    }
    moc3Motion_.RegisterMotions(metas, baseDir, *moc3Model_);
    moc3IdleMotion_.RegisterMotions(metas, baseDir, *moc3Model_);
  }

  // Build Part ID lookup table
  std::unordered_map<std::string, int> partIdToIdx;
  const int partCount = moc3Model_->GetPartCount();
  for (int i = 0; i < partCount; ++i) {
    partIdToIdx[moc3Model_->GetPartId(i)] = i;
  }

  // 1. Apply .pose3.json mutually-exclusive Part visibility groups (including Link arrays!)
  moc3PoseGroups_.clear();
  bool anyPartMutedByPoseOrMotion = false;
  if (!manifest_.moc3Runtime.pose3.empty()) {
    const auto posePath = baseDir / std::filesystem::u8path(manifest_.moc3Runtime.pose3);
    std::ifstream pfs(posePath, std::ios::binary);
    if (pfs) {
      nlohmann::json poseDoc = nlohmann::json::parse(pfs, nullptr, false);
      if (poseDoc.is_object() && poseDoc.contains("Groups") && poseDoc["Groups"].is_array()) {
        float* partOps = moc3Model_->GetPartOpacities();
        if (partOps) {
          for (const auto& grp : poseDoc["Groups"]) {
            if (!grp.is_array() || grp.empty()) continue;
            std::vector<Moc3PoseGroupItem> groupItems;
            bool firstApplied = false;
            for (const auto& item : grp) {
              if (!item.is_object() || !item.contains("Id") || !item["Id"].is_string()) continue;
              const std::string pid = item["Id"].get<std::string>();
              auto it = partIdToIdx.find(pid);
              if (it == partIdToIdx.end()) continue;
              Moc3PoseGroupItem pgi;
              pgi.partIdx = it->second;
              if (item.contains("Link") && item["Link"].is_array()) {
                for (const auto& lk : item["Link"]) {
                  if (!lk.is_string()) continue;
                  auto lit = partIdToIdx.find(lk.get<std::string>());
                  if (lit != partIdToIdx.end()) pgi.linkPartIndices.push_back(lit->second);
                }
              }
              const float targetOp = firstApplied ? 0.0f : 1.0f;
              if (!firstApplied) firstApplied = true;
              else anyPartMutedByPoseOrMotion = true;
              partOps[pgi.partIdx] = targetOp;
              for (int lIdx : pgi.linkPartIndices) {
                partOps[lIdx] = targetOp;
              }
              groupItems.push_back(std::move(pgi));
            }
            if (groupItems.size() >= 2) {
              moc3PoseGroups_.push_back(std::move(groupItems));
            }
          }
        }
      }
    }
  }

  // 2. For VTS / Cubism models without .pose3.json (e.g. hiyori_vts!), extract resting PartOpacity
  //    from the Idle motion (or first motion with PartOpacity curves) at t=0, plus resting limb pose defaults!
  moc3RestingParams_.clear();
  moc3IdleMotionId_.clear();
  {
    const std::string idleId = moc3Motion_.FindPreferredIdleMotionId(manifest_.moc3Runtime.idleMotion);
    moc3IdleMotionId_ = idleId;
    idleMotionEnabled_ = true;
    if (!moc3IdleMotionId_.empty()) {
      moc3IdleMotion_.Play(moc3IdleMotionId_, /*overrideLoop=*/true, /*loopVal=*/true);
    }
    std::string partOpMotionId = idleId;
    std::unordered_map<int, float> idlePartOps;
    std::unordered_map<int, float> idleParams;
    if (!partOpMotionId.empty()) {
      moc3Motion_.SampleMotionAtTime(partOpMotionId, 0.0f, *moc3Model_, idlePartOps, idleParams);
    }
    if (idlePartOps.empty() && !anyPartMutedByPoseOrMotion) {
      const std::string fallbackId = moc3Motion_.FindFirstPartOpacityMotionId(*moc3Model_);
      if (!fallbackId.empty() && fallbackId != partOpMotionId) {
        std::unordered_map<int, float> tmpParams;
        moc3Motion_.SampleMotionAtTime(fallbackId, 0.0f, *moc3Model_, idlePartOps, tmpParams);
      }
    }
    if (!anyPartMutedByPoseOrMotion && !idlePartOps.empty()) {
      float* partOps = moc3Model_->GetPartOpacities();
      if (partOps) {
        for (const auto& [pIdx, opVal] : idlePartOps) {
          if (pIdx >= 0 && pIdx < partCount) {
            partOps[pIdx] = opVal;
            if (opVal < 0.5f) anyPartMutedByPoseOrMotion = true;
          }
        }
      }
    }
    // Extract resting limb pose defaults (Arm/Hand/Shoulder) ONLY from an explicit Idle motion at t=0
    // (e.g. hiyori_m02 sets ParamArmLA/RA = -8.7 so arms hang cleanly at sides instead of sticking out at 0.0!)
    if (!idleId.empty() && !idleParams.empty()) {
      auto isLimbRestParam = [](const std::string& pid) -> bool {
        std::string low = pid;
        std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) {
          return static_cast<char>(std::tolower(c));
        });
        return low.rfind("paramarm", 0) == 0 || low.rfind("param_arm", 0) == 0 ||
               low.rfind("paramhand", 0) == 0 || low.rfind("param_hand", 0) == 0 ||
               low.rfind("paramshoulder", 0) == 0 || low.rfind("param_shoulder", 0) == 0;
      };
      for (const auto& [pIdx, val] : idleParams) {
        if (pIdx < 0 || pIdx >= moc3Model_->GetParameterCount()) continue;
        const std::string pidStr = moc3Model_->GetParameterId(pIdx);
        if (isLimbRestParam(pidStr) && std::isfinite(val)) {
          moc3RestingParams_[pidStr] = std::clamp(
              val, moc3Model_->GetParameterMin(pIdx), moc3Model_->GetParameterMax(pIdx));
        }
      }
    }
  }

  // 3. Final safety net: if neither .pose3.json nor any motion muted alternate arm Parts,
  //    prevent duplicate overlapping arm layers (e.g. PartArmA + PartArmB both visible at once).
  if (!anyPartMutedByPoseOrMotion) {
    float* partOps = moc3Model_->GetPartOpacities();
    if (partOps) {
      static constexpr std::pair<const char*, const char*> kArmSwapPairs[] = {
          {"PartArmA", "PartArmB"},
          {"PartArmLA", "PartArmLB"},
          {"PartArmRA", "PartArmRB"},
          {"PART_ARM_A", "PART_ARM_B"},
          {"PART_ARM_L_A", "PART_ARM_L_B"},
          {"PART_ARM_R_A", "PART_ARM_R_B"},
      };
      for (const auto& [primaryId, altId] : kArmSwapPairs) {
        auto itA = partIdToIdx.find(primaryId);
        auto itB = partIdToIdx.find(altId);
        if (itA != partIdToIdx.end() && itB != partIdToIdx.end() &&
            partOps[itA->second] > 0.5f && partOps[itB->second] > 0.5f) {
          partOps[itB->second] = 0.0f;
        }
      }
    }
  }

  // Snapshot resting Part opacities (post-.pose3.json & Idle PartOpacity) so .motion3.json curves restore cleanly
  {
    const float* partOps = moc3Model_->GetPartOpacities();
    moc3BasePartOpacities_.assign(static_cast<size_t>(std::max(0, partCount)), 1.0f);
    if (partOps && partCount > 0) {
      std::memcpy(moc3BasePartOpacities_.data(), partOps, static_cast<size_t>(partCount) * sizeof(float));
    }
  }

  // Map parameter IDs & initialize uiParams_ / uiCustomParams_ to the .moc3 model's OWN resting defaults!
  moc3ParamIdToIdx_.clear();
  uiCustomParams_.clear();
  activeExprCustomParams_.clear();
  uiParams_ = ParamValues();
  const int pCount = moc3Model_->GetParameterCount();
  for (int i = 0; i < pCount; ++i) {
    const std::string pidStr = moc3Model_->GetParameterId(i);
    moc3ParamIdToIdx_[pidStr] = i;
    float defVal = moc3Model_->GetParameterDefault(i);
    auto restIt = moc3RestingParams_.find(pidStr);
    if (restIt != moc3RestingParams_.end()) {
      defVal = restIt->second;
    }
    if (auto pid = ParamIdFromName(pidStr)) {
      uiParams_[*pid] = defVal;
    }
    uiCustomParams_[pidStr] = defVal;
  }
  moc3DefaultUiParams_ = uiParams_;

  // Populate lightweight parts_ metadata (1 per ArtMesh) so Layers UI, visibility toggles, and status work seamlessly
  parts_.clear();
  parts_.reserve(static_cast<size_t>(drawableCount));
  partIndexById_.clear();
  for (int m = 0; m < drawableCount; ++m) {
    LoadedPart lp;
    lp.meta.id = moc3Model_->GetDrawableId(m);
    lp.meta.name = lp.meta.id;
    lp.meta.nameZh = lp.meta.id;
    lp.meta.group = "moc3";
    lp.meta.zIndex = static_cast<float>(moc3Model_->GetDrawableDrawOrder(m));
    lp.meta.visible = true;
    lp.meta.opacity = 1.0f;
    lp.meta.blendMode = MapMoc3BlendMode(
        moc3Drawables_[static_cast<size_t>(m)].constantFlags,
        moc3Drawables_[static_cast<size_t>(m)].extendedBlendMode);
    lp.baseOrderIndex = static_cast<size_t>(m);
    lp.baseVertexLocation = moc3Drawables_[static_cast<size_t>(m)].baseVertex;
    lp.startIndexLocation = moc3Drawables_[static_cast<size_t>(m)].startIndex;
    lp.indexCount = moc3Drawables_[static_cast<size_t>(m)].indexCount;
    lp.vertCount = moc3Drawables_[static_cast<size_t>(m)].vertexCount;
    partIndexById_[lp.meta.id] = parts_.size();
    parts_.push_back(std::move(lp));
  }

  sharedPosBuffer_ = std::move(posBuf);
  sharedUvBuffer_ = std::move(uvBuf);
  sharedIndexBuffer_ = std::move(idxBuf);
  sharedWireIndexBuffer_ = std::move(wireBuf);
  totalVertices_ = runningVerts;
  sharedStagingPos_.assign(static_cast<size_t>(runningVerts) * 2, 0.0f);
  sharedVbDirty_ = true;
  vramEstimateBytes_ = totalVram;
  croppedPartCount_ = 0;
  savedVramCropBytes_ = 0;

  physicsCfg_ = manifest_.physics.defaults;
  physics_.ConfigureFromSpec(manifest_.physics);
  activeExpression_ = "default";
  activeExpressions_.clear();
  moc3Active_ = true;
  modelLoaded_ = true;
  hasDeformedFrame_ = false;
  forceFullDeform_ = true;

  UpdateMoc3Deformation(uiParams_, 0.0f, 0.0f, false);
  return true;
}

void LangRigEngine::UpdateMoc3Deformation(
    const ParamValues& solvedParams,
    float dt,
    float timeSec,
    bool runPhysics,
    const std::unordered_map<std::string, float>* poseExtraParams) {
  if (!moc3Active_ || !moc3Model_) return;

  float* pVals = moc3Model_->GetParameterValues();
  const int pCount = moc3Model_->GetParameterCount();
  if (!pVals || pCount <= 0) return;

  // 1. Reset to .moc3 native defaults + Idle resting limb defaults & resting Part opacities
  for (int i = 0; i < pCount; ++i) {
    pVals[i] = moc3Model_->GetParameterDefault(i);
  }
  for (const auto& [k, val] : moc3RestingParams_) {
    auto it = moc3ParamIdToIdx_.find(k);
    if (it != moc3ParamIdToIdx_.end() && std::isfinite(val)) {
      pVals[it->second] = val;
    }
  }
  if (!moc3BasePartOpacities_.empty()) {
    float* partOps = moc3Model_->GetPartOpacities();
    const int partCount = moc3Model_->GetPartCount();
    if (partOps && partCount == static_cast<int>(moc3BasePartOpacities_.size())) {
      std::memcpy(partOps, moc3BasePartOpacities_.data(), static_cast<size_t>(partCount) * sizeof(float));
    }
  }

  auto applyPoseGroups = [&]() {
    if (moc3PoseGroups_.empty()) return;
    float* partOps = moc3Model_->GetPartOpacities();
    const int partCount = moc3Model_->GetPartCount();
    if (!partOps || partCount <= 0) return;
    for (const auto& grp : moc3PoseGroups_) {
      int winner = 0;
      float bestOp = -1.0f;
      for (size_t gi = 0; gi < grp.size(); ++gi) {
        const int pidx = grp[gi].partIdx;
        if (pidx >= 0 && pidx < partCount && partOps[pidx] > bestOp) {
          bestOp = partOps[pidx];
          winner = static_cast<int>(gi);
        }
      }
      for (size_t gi = 0; gi < grp.size(); ++gi) {
        const float op = (static_cast<int>(gi) == winner) ? std::max(0.0f, bestOp) : 0.0f;
        if (grp[gi].partIdx >= 0 && grp[gi].partIdx < partCount) {
          partOps[grp[gi].partIdx] = op;
        }
        for (int lIdx : grp[gi].linkPartIndices) {
          if (lIdx >= 0 && lIdx < partCount) partOps[lIdx] = op;
        }
      }
    }
  };

  auto isUserSliderEdited = [&](const std::string& pidStr, int idx) -> bool {
    auto uit = uiCustomParams_.find(pidStr);
    if (uit == uiCustomParams_.end()) return false;
    float restDef = moc3Model_->GetParameterDefault(idx);
    auto rit = moc3RestingParams_.find(pidStr);
    if (rit != moc3RestingParams_.end()) restDef = rit->second;
    return std::fabs(uit->second - restDef) > 1e-4f;
  };
  auto isUserStdEdited = [&](ParamId id) -> bool {
    return std::fabs(uiParams_[id] - moc3DefaultUiParams_[id]) > 1e-4f;
  };

  // 1b. Evaluate VTS-style looping background IdleAnimation underneath live tracking & user controls!
  //     When tracking is OFF and sliders are at rest, full IdleAnimation plays naturally.
  //     When VTS tracking or cursor gaze is ON, tracked params layer cleanly on top while untracked
  //     Idle curves (arms, hands, ahoge, swirl eyes, PartArmA/B) stay alive underneath!
  std::vector<uint8_t> idleDriven(static_cast<size_t>(pCount), 0);
  const bool runIdleLayer =
      idleMotionEnabled_ && !moc3Motion_.IsActive() &&
      (!poseExtraParams || poseExtraParams->empty()) &&
      moc3IdleMotion_.IsActive();
  if (runIdleLayer) {
    moc3IdleMotion_.Evaluate(
        runPhysics ? dt : 0.0f, *moc3Model_,
        manifest_.moc3Runtime.eyeBlinkParams, manifest_.moc3Runtime.lipSyncParams,
        &idleDriven);
    applyPoseGroups();
  }

  // 2. Apply custom UI parameter sliders (only override Idle-driven params if the user actually edited them)
  for (const auto& [k, val] : uiCustomParams_) {
    auto it = moc3ParamIdToIdx_.find(k);
    if (it != moc3ParamIdToIdx_.end() && std::isfinite(val)) {
      if (!idleDriven[static_cast<size_t>(it->second)] || isUserSliderEdited(k, it->second)) {
        pVals[it->second] = val;
      }
    }
  }

  // 3. Apply live solved standard LangRig parameters (supports BOTH Cubism 3/4/5 CamelCase AND Cubism 2.1 UPPERCASE IDs!)
  //    During active IdleAnimation without live tracking, untouched resting sliders do NOT clobber Idle curves!
  std::vector<uint8_t> stdDriven(static_cast<size_t>(pCount), 0);
  const float blinkRatioL =
      (physicsCfg_.autoBlink && !vtsActive_ && uiParams_[ParamId::ParamEyeLOpen] > 1e-4f)
          ? std::clamp(solvedParams[ParamId::ParamEyeLOpen] / uiParams_[ParamId::ParamEyeLOpen], 0.0f, 1.0f)
          : 1.0f;
  const float blinkRatioR =
      (physicsCfg_.autoBlink && !vtsActive_ && uiParams_[ParamId::ParamEyeROpen] > 1e-4f)
          ? std::clamp(solvedParams[ParamId::ParamEyeROpen] / uiParams_[ParamId::ParamEyeROpen], 0.0f, 1.0f)
          : 1.0f;

  auto applyStdParam = [&](const char* name, ParamId id, const char* legacyUpper = nullptr) {
    auto it = moc3ParamIdToIdx_.find(name);
    if (it == moc3ParamIdToIdx_.end() && legacyUpper) {
      it = moc3ParamIdToIdx_.find(legacyUpper);
    }
    if (it == moc3ParamIdToIdx_.end()) return;
    const int idx = it->second;
    const bool byIdle = idleDriven[static_cast<size_t>(idx)] != 0;
    const bool liveOverride = vtsActive_ || isUserStdEdited(id);
    if (byIdle && !liveOverride) {
      if (id == ParamId::ParamEyeLOpen) {
        pVals[idx] *= blinkRatioL;
      } else if (id == ParamId::ParamEyeROpen) {
        pVals[idx] *= blinkRatioR;
      }
      return;
    }
    const float v = solvedParams[id];
    if (std::isfinite(v)) {
      pVals[idx] = v;
      stdDriven[static_cast<size_t>(idx)] = 1;
    }
  };
  applyStdParam("ParamAngleX", ParamId::ParamAngleX, "PARAM_ANGLE_X");
  applyStdParam("ParamAngleY", ParamId::ParamAngleY, "PARAM_ANGLE_Y");
  applyStdParam("ParamAngleZ", ParamId::ParamAngleZ, "PARAM_ANGLE_Z");
  applyStdParam("ParamEyeLOpen", ParamId::ParamEyeLOpen, "PARAM_EYE_L_OPEN");
  applyStdParam("ParamEyeROpen", ParamId::ParamEyeROpen, "PARAM_EYE_R_OPEN");
  applyStdParam("ParamEyeLSmile", ParamId::ParamEyeLSmile, "PARAM_EYE_L_SMILE");
  applyStdParam("ParamEyeRSmile", ParamId::ParamEyeRSmile, "PARAM_EYE_R_SMILE");
  applyStdParam("ParamEyeBallX", ParamId::ParamEyeBallX, "PARAM_EYE_BALL_X");
  applyStdParam("ParamEyeBallY", ParamId::ParamEyeBallY, "PARAM_EYE_BALL_Y");
  applyStdParam("ParamBrowLY", ParamId::ParamBrowLY, "PARAM_BROW_L_Y");
  applyStdParam("ParamBrowRY", ParamId::ParamBrowRY, "PARAM_BROW_R_Y");
  applyStdParam("ParamBrowLAngle", ParamId::ParamBrowLAngle, "PARAM_BROW_L_ANGLE");
  applyStdParam("ParamBrowRAngle", ParamId::ParamBrowRAngle, "PARAM_BROW_R_ANGLE");
  applyStdParam("ParamBrowLForm", ParamId::ParamBrowLForm, "PARAM_BROW_L_FORM");
  applyStdParam("ParamBrowRForm", ParamId::ParamBrowRForm, "PARAM_BROW_R_FORM");
  applyStdParam("ParamMouthOpenY", ParamId::ParamMouthOpenY, "PARAM_MOUTH_OPEN_Y");
  // Support models (like akari_vts) whose mouth-open parameter is named "ParamMouthOpen"
  if (moc3ParamIdToIdx_.find("ParamMouthOpenY") == moc3ParamIdToIdx_.end() &&
      moc3ParamIdToIdx_.find("PARAM_MOUTH_OPEN_Y") == moc3ParamIdToIdx_.end()) {
    applyStdParam("ParamMouthOpen", ParamId::ParamMouthOpenY, "PARAM_MOUTH_OPEN");
  }
  if (!manifest_.moc3Runtime.lipSyncParams.empty()) {
    const float mouthVal = solvedParams[ParamId::ParamMouthOpenY];
    if (std::isfinite(mouthVal) && mouthVal > 1e-4f) {
      for (const auto& lp : manifest_.moc3Runtime.lipSyncParams) {
        auto it = moc3ParamIdToIdx_.find(lp);
        if (it != moc3ParamIdToIdx_.end() && !stdDriven[static_cast<size_t>(it->second)]) {
          pVals[it->second] = mouthVal;
          stdDriven[static_cast<size_t>(it->second)] = 1;
        }
      }
    }
  }
  applyStdParam("ParamMouthForm", ParamId::ParamMouthForm, "PARAM_MOUTH_FORM");
  applyStdParam("ParamMouthFunnel", ParamId::ParamMouthFunnel, "PARAM_MOUTH_FUNNEL");
  applyStdParam("ParamMouthPucker", ParamId::ParamMouthPucker, "PARAM_MOUTH_PUCKER");
  applyStdParam("ParamMouthX", ParamId::ParamMouthX, "PARAM_MOUTH_X");
  applyStdParam("ParamCheek", ParamId::ParamCheek, "PARAM_CHEEK");
  applyStdParam("ParamCheekPuff", ParamId::ParamCheekPuff, "PARAM_CHEEK_PUFF");
  applyStdParam("ParamBodyAngleX", ParamId::ParamBodyAngleX, "PARAM_BODY_ANGLE_X");
  applyStdParam("ParamBodyAngleY", ParamId::ParamBodyAngleY, "PARAM_BODY_ANGLE_Y");
  applyStdParam("ParamBodyAngleZ", ParamId::ParamBodyAngleZ, "PARAM_BODY_ANGLE_Z");
  applyStdParam("ParamMouthTongueOut", ParamId::ParamMouthTongueOut, "PARAM_TONGUE");

  // 3a. Synchronized Breath: always respects Studio's breathEnabled / breathSpeed / breathAmp across ALL models!
  const float breath01 = std::clamp(solvedParams[ParamId::ParamBreath], 0.0f, 1.0f);
  {
    auto bit = moc3ParamIdToIdx_.find("ParamBreath");
    if (bit == moc3ParamIdToIdx_.end()) bit = moc3ParamIdToIdx_.find("PARAM_BREATH");
    if (bit != moc3ParamIdToIdx_.end()) {
      const int bIdx = bit->second;
      const std::string bName = moc3Model_->GetParameterId(bIdx);
      if (physicsCfg_.breathEnabled) {
        const float bMin = moc3Model_->GetParameterMin(bIdx);
        const float bMax = moc3Model_->GetParameterMax(bIdx);
        pVals[bIdx] = bMin + (bMax - bMin) * breath01;
        stdDriven[static_cast<size_t>(bIdx)] = 1;
      } else if (!isUserSliderEdited(bName, bIdx)) {
        pVals[bIdx] = moc3Model_->GetParameterDefault(bIdx);
      }
    }
  }

  // 3b. Apply custom .vtube.json ParameterSettings bindings (UseBreathing, UseBlinking, ParamStep, TongueOut->ShockEyes, etc.)
  auto resolveVtubeInput = [&](const std::string& inp, float& outVal, bool& outIsLive) -> bool {
    outIsLive = vtsActive_;
    if (inp == "FaceAngleX") { outVal = solvedParams[ParamId::ParamAngleX]; outIsLive = outIsLive || isUserStdEdited(ParamId::ParamAngleX); return true; }
    if (inp == "FaceAngleY") { outVal = solvedParams[ParamId::ParamAngleY]; outIsLive = outIsLive || isUserStdEdited(ParamId::ParamAngleY); return true; }
    if (inp == "FaceAngleZ") { outVal = solvedParams[ParamId::ParamAngleZ]; outIsLive = outIsLive || isUserStdEdited(ParamId::ParamAngleZ); return true; }
    if (inp == "FacePositionX") { outVal = solvedParams[ParamId::ParamBodyPosX] * 10.0f; outIsLive = outIsLive || isUserStdEdited(ParamId::ParamBodyPosX); return true; }
    if (inp == "FacePositionY") { outVal = solvedParams[ParamId::ParamBodyPosY] * 10.0f; outIsLive = outIsLive || isUserStdEdited(ParamId::ParamBodyPosY); return true; }
    if (inp == "FacePositionZ") { outVal = solvedParams[ParamId::ParamBodyPosZ] * 10.0f; outIsLive = outIsLive || isUserStdEdited(ParamId::ParamBodyPosZ); return true; }
    if (inp == "EyeOpenLeft") { outVal = std::clamp(solvedParams[ParamId::ParamEyeLOpen], 0.0f, 1.0f); outIsLive = outIsLive || isUserStdEdited(ParamId::ParamEyeLOpen); return true; }
    if (inp == "EyeOpenRight") { outVal = std::clamp(solvedParams[ParamId::ParamEyeROpen], 0.0f, 1.0f); outIsLive = outIsLive || isUserStdEdited(ParamId::ParamEyeROpen); return true; }
    if (inp == "EyeRightX" || inp == "EyeLeftX") { outVal = -solvedParams[ParamId::ParamEyeBallX]; outIsLive = outIsLive || isUserStdEdited(ParamId::ParamEyeBallX); return true; }
    if (inp == "EyeRightY" || inp == "EyeLeftY") { outVal = solvedParams[ParamId::ParamEyeBallY]; outIsLive = outIsLive || isUserStdEdited(ParamId::ParamEyeBallY); return true; }
    if (inp == "BrowLeftY") { outVal = 0.5f + 0.5f * solvedParams[ParamId::ParamBrowLY]; outIsLive = outIsLive || isUserStdEdited(ParamId::ParamBrowLY); return true; }
    if (inp == "BrowRightY") { outVal = 0.5f + 0.5f * solvedParams[ParamId::ParamBrowRY]; outIsLive = outIsLive || isUserStdEdited(ParamId::ParamBrowRY); return true; }
    if (inp == "Brows") { outVal = 0.5f + 0.25f * (solvedParams[ParamId::ParamBrowLY] + solvedParams[ParamId::ParamBrowRY]); outIsLive = outIsLive || isUserStdEdited(ParamId::ParamBrowLY) || isUserStdEdited(ParamId::ParamBrowRY); return true; }
    if (inp == "MouthOpen") { outVal = std::clamp(solvedParams[ParamId::ParamMouthOpenY], 0.0f, 1.0f); outIsLive = outIsLive || isUserStdEdited(ParamId::ParamMouthOpenY); return true; }
    if (inp == "MouthSmile") { outVal = std::clamp(0.5f + 0.5f * solvedParams[ParamId::ParamMouthForm], 0.0f, 1.0f); outIsLive = outIsLive || isUserStdEdited(ParamId::ParamMouthForm); return true; }
    if (inp == "MouthX") { outVal = solvedParams[ParamId::ParamMouthX]; outIsLive = outIsLive || isUserStdEdited(ParamId::ParamMouthX); return true; }
    if (inp == "MouthFunnel") { outVal = std::clamp(solvedParams[ParamId::ParamMouthFunnel], 0.0f, 1.0f); outIsLive = outIsLive || isUserStdEdited(ParamId::ParamMouthFunnel); return true; }
    if (inp == "MouthPucker") { outVal = std::clamp(solvedParams[ParamId::ParamMouthPucker], 0.0f, 1.0f); outIsLive = outIsLive || isUserStdEdited(ParamId::ParamMouthPucker); return true; }
    if (inp == "TongueOut") { outVal = std::clamp(solvedParams[ParamId::ParamMouthTongueOut], 0.0f, 1.0f); outIsLive = outIsLive || isUserStdEdited(ParamId::ParamMouthTongueOut); return true; }
    if (inp == "CheekPuff") { outVal = std::clamp(solvedParams[ParamId::ParamCheekPuff], 0.0f, 1.0f); outIsLive = outIsLive || isUserStdEdited(ParamId::ParamCheekPuff); return true; }
    return false;
  };

  bool stepDriven = false;
  if (!manifest_.moc3Runtime.vtubeParamBindings.empty()) {
    for (const auto& vb : manifest_.moc3Runtime.vtubeParamBindings) {
      auto it = moc3ParamIdToIdx_.find(vb.outputLive2D);
      if (it == moc3ParamIdToIdx_.end()) continue;
      const int idx = it->second;
      if (isUserSliderEdited(vb.outputLive2D, idx)) continue;

      // VTS UseBreathing binding (e.g. Auto Breath or custom breath-coupled params)
      if (vb.useBreathing && vb.input.empty()) {
        if (physicsCfg_.breathEnabled) {
          float mapped = vb.outputMin + (vb.outputMax - vb.outputMin) * breath01;
          if (vb.clampOutput) {
            mapped = std::clamp(mapped, std::min(vb.outputMin, vb.outputMax), std::max(vb.outputMin, vb.outputMax));
          }
          if (std::isfinite(mapped)) {
            pVals[idx] = mapped;
            stdDriven[static_cast<size_t>(idx)] = 1;
          }
        }
        continue;
      }

      if (stdDriven[static_cast<size_t>(idx)]) continue;
      float inVal = 0.0f;
      bool isLive = false;
      if (!resolveVtubeInput(vb.input, inVal, isLive)) continue;
      if (idleDriven[static_cast<size_t>(idx)] && !isLive) continue;

      const float inSpan = vb.inputMax - vb.inputMin;
      if (std::fabs(inSpan) < 1e-6f) continue;
      float t = (inVal - vb.inputMin) / inSpan;
      if (vb.clampInput) t = std::clamp(t, 0.0f, 1.0f);
      float mapped = vb.outputMin + (vb.outputMax - vb.outputMin) * t;
      if (vb.useBreathing && physicsCfg_.breathEnabled) {
        mapped += (vb.outputMax - vb.outputMin) * (breath01 - 0.5f) * 0.15f;
      }
      if (vb.useBlinking && physicsCfg_.autoBlink && !vtsActive_) {
        mapped *= std::min(blinkRatioL, blinkRatioR);
      }
      if (vb.clampOutput) {
        const float lo = std::min(vb.outputMin, vb.outputMax);
        const float hi = std::max(vb.outputMin, vb.outputMax);
        mapped = std::clamp(mapped, lo, hi);
      }
      if (std::isfinite(mapped)) {
        pVals[idx] = mapped;
        if (vb.outputLive2D == "ParamStep") stepDriven = true;
      }
    }
  }
  // Built-in ParamStep mapping fallback for models (like hiyori) loaded before vtubeParamBindings existed
  if (!stepDriven) {
    auto it = moc3ParamIdToIdx_.find("ParamStep");
    if (it != moc3ParamIdToIdx_.end() && !isUserSliderEdited("ParamStep", it->second) &&
        (!idleDriven[static_cast<size_t>(it->second)] || vtsActive_ || isUserStdEdited(ParamId::ParamAngleX))) {
      const float stepVal = std::clamp(solvedParams[ParamId::ParamAngleX] * (10.0f / 30.0f), -10.0f, 10.0f);
      pVals[it->second] = stepVal;
    }
  }
  // Subtle 6DoF root position glide during live VTS face tracking (matching VTS ModelPositionMovement)
  if (vtsActive_) {
    const float scaleX = manifest_.moc3Runtime.usePositionMovement
                             ? std::clamp(manifest_.moc3Runtime.posMoveX * 0.35f, 0.0f, 5.0f)
                             : 2.2f;
    const float scaleY = manifest_.moc3Runtime.usePositionMovement
                             ? std::clamp(manifest_.moc3Runtime.posMoveY * 0.30f, 0.0f, 4.5f)
                             : 1.8f;
    auto applyPosParam = [&](const char* pidStr, float v) {
      auto it = moc3ParamIdToIdx_.find(pidStr);
      if (it != moc3ParamIdToIdx_.end() && !isUserSliderEdited(pidStr, it->second) && std::isfinite(v)) {
        pVals[it->second] = v;
      }
    };
    applyPosParam("ParamPositionX", solvedParams[ParamId::ParamBodyPosX] * scaleX);
    applyPosParam("ParamPositionY", solvedParams[ParamId::ParamBodyPosY] * scaleY);
  }

  // Also apply any explicit eyeBlinkParams from model3.json Groups (e.g. non-standard eye IDs)
  if (physicsCfg_.autoBlink && !vtsActive_ && !manifest_.moc3Runtime.eyeBlinkParams.empty()) {
    const float blinkMul = std::min(blinkRatioL, blinkRatioR);
    for (const auto& bp : manifest_.moc3Runtime.eyeBlinkParams) {
      auto it = moc3ParamIdToIdx_.find(bp);
      if (it != moc3ParamIdToIdx_.end() && bp != "ParamEyeLOpen" && bp != "ParamEyeROpen") {
        pVals[it->second] *= blinkMul;
      }
    }
  }

  // Apply raw VTS custom params if active
  if (vtsActive_ && !vtsRawMap_.empty()) {
    for (const auto& [k, val] : vtsRawMap_) {
      auto it = moc3ParamIdToIdx_.find(k);
      if (it != moc3ParamIdToIdx_.end() && std::isfinite(val)) {
        pVals[it->second] = val;
      }
    }
  }

  // 4. Evaluate explicit user-triggered .motion3.json animation clip (BEFORE expressions & physics so physics reacts live!)
  if (moc3Motion_.IsActive()) {
    moc3Motion_.Evaluate(
        runPhysics ? dt : 0.0f, *moc3Model_, manifest_.moc3Runtime.eyeBlinkParams, manifest_.moc3Runtime.lipSyncParams);
    applyPoseGroups();
  }

  // 5. Apply active expressions (supports both single preset & VTS-style stackable .exp3.json toggles!)
  auto applyExprById = [&](const std::string& exprId) {
    if (exprId.empty() || exprId == "default") return;
    for (const auto& ep : manifest_.expressions) {
      if (ep.id == exprId) {
        for (const auto& [k, op] : ep.rawParams) {
          auto it = moc3ParamIdToIdx_.find(k);
          if (it == moc3ParamIdToIdx_.end()) continue;
          const int idx = it->second;
          if (op.blend == ExpressionBlendMode::Add) {
            pVals[idx] += op.value;
          } else if (op.blend == ExpressionBlendMode::Multiply) {
            pVals[idx] *= op.value;
          } else {
            pVals[idx] = op.value;
          }
        }
        break;
      }
    }
  };
  if (!activeExpressions_.empty()) {
    for (const auto& eid : activeExpressions_) {
      applyExprById(eid);
    }
  } else if (!activeExpression_.empty() && activeExpression_ != "default") {
    applyExprById(activeExpression_);
  }

  // 6. Apply explicit offscreen pose override parameters (for CLI/MCP render snapshots)
  if (poseExtraParams && !poseExtraParams->empty()) {
    for (const auto& [k, val] : *poseExtraParams) {
      auto it = moc3ParamIdToIdx_.find(k);
      if (it != moc3ParamIdToIdx_.end() && std::isfinite(val)) {
        pVals[it->second] = val;
      }
    }
  }

  // 6b. Subtle transient VTS-style elastic drag lean BEFORE clamping & .physics3 evaluation
  if (runPhysics && physicsCfg_.enabled && (!poseExtraParams || poseExtraParams->empty()) &&
      (std::fabs(dragTiltZ_) > 1e-4f || std::fabs(dragTiltY_) > 1e-4f)) {
    auto addNamed = [&](const char* a, const char* b, float delta) {
      auto it = moc3ParamIdToIdx_.find(a);
      if (it == moc3ParamIdToIdx_.end() && b) it = moc3ParamIdToIdx_.find(b);
      if (it != moc3ParamIdToIdx_.end()) {
        pVals[it->second] += delta;
      }
    };
    addNamed("ParamAngleZ", "PARAM_ANGLE_Z", dragTiltZ_);
    addNamed("ParamBodyAngleZ", "PARAM_BODY_ANGLE_Z", dragTiltZ_ * 0.45f);
    addNamed("ParamAngleY", "PARAM_ANGLE_Y", dragTiltY_);
    addNamed("ParamBodyAngleY", "PARAM_BODY_ANGLE_Y", dragTiltY_ * 0.40f);
  }

  // Clamp inputs to valid parameter ranges before physics
  for (int i = 0; i < pCount; ++i) {
    pVals[i] = std::clamp(pVals[i], moc3Model_->GetParameterMin(i), moc3Model_->GetParameterMax(i));
  }

  // 7. Run native .physics3.json multi-pendulum solver with VTS-style dragging physics inertia & trailing wind
  if (runPhysics && physicsCfg_.enabled && moc3Physics_.IsLoaded()) {
    const float intensity =
        std::clamp(physicsCfg_.hairStiffness * manifest_.moc3Runtime.physicsStrengthScale, 0.0f, 2.5f);
    const float dragS = ClampF(physicsCfg_.dragPhysicsStrength, 0.0f, 2.5f);
    const float dragForceX =
        (!poseExtraParams || poseExtraParams->empty())
            ? SoftClamp((-dragVelX_ * 0.78f - dragAccX_ * 0.052f) * dragS, 1.65f, 0.72f)
            : 0.0f;
    const float dragForceY =
        (!poseExtraParams || poseExtraParams->empty())
            ? SoftClamp((-dragVelY_ * 0.68f - dragAccY_ * 0.048f) * dragS, 1.35f, 0.72f)
            : 0.0f;
    moc3Physics_.Evaluate(dt, *moc3Model_, intensity, dragForceX, dragForceY);
  }

  // 7. Evaluate full Cubism deformer/keyform/blendshape graph (pure C++20 Zero-DLL!)
  moc3Model_->Update();

  // 8. Transform deformed vertices into LangRig canvas pixels & update draw order
  const int drawableCount = moc3Model_->GetDrawableCount();
  for (int m = 0; m < drawableCount; ++m) {
    const auto& db = moc3Drawables_[static_cast<size_t>(m)];
    const auto* pos = moc3Model_->GetDrawableVertexPositions(m);
    if (!pos || db.vertexCount == 0) continue;

    float* dst = sharedStagingPos_.data() + static_cast<size_t>(db.baseVertex) * 2;
    for (uint32_t v = 0; v < db.vertexCount; ++v) {
      dst[v * 2 + 0] = (moc3RawOriginX_ + pos[v].X * moc3RawPpu_) * moc3CanvasScale_;
      dst[v * 2 + 1] = (moc3RawOriginY_ - pos[v].Y * moc3RawPpu_) * moc3CanvasScale_;
    }

    if (static_cast<size_t>(m) < parts_.size()) {
      auto& lp = parts_[static_cast<size_t>(m)];
      lp.liveOpacity = moc3Model_->GetDrawableOpacity(m) * lp.meta.opacity;
      lp.deformedPositions.assign(dst, dst + static_cast<size_t>(db.vertexCount) * 2);
    }
  }

  // Sort drawables by Cubism runtime render order
  moc3SortedDrawables_.resize(static_cast<size_t>(drawableCount));
  std::iota(moc3SortedDrawables_.begin(), moc3SortedDrawables_.end(), 0);
  std::stable_sort(
      moc3SortedDrawables_.begin(),
      moc3SortedDrawables_.end(),
      [&](int a, int b) {
        return moc3Model_->GetDrawableRenderOrder(a) < moc3Model_->GetDrawableRenderOrder(b);
      });

  sharedVbDirty_ = true;
  hasDeformedFrame_ = true;
  lastFrameVisualChanged_ = true;
  lastDeformedParams_ = solvedParams;
  lastFrameDeformedParts_ = static_cast<uint32_t>(drawableCount);
  lastFrameDeformedVerts_ = static_cast<uint32_t>(totalVertices_);
  fTimeSec_ = timeSec;
}

void LangRigEngine::DrawMoc3MeshRaw(
    const Moc3DrawableBinding& db,
    ID3D11ShaderResourceView* srv,
    float opacity,
    int mode,
    float useClip,
    int blendMode,
    const float mulRgb[3],
    const float scrRgb[3],
    bool useTint) {
  if (!vsCbValid_ ||
      lastVsCanvasW_ != curCanvasW_ || lastVsCanvasH_ != curCanvasH_ ||
      lastVsViewportW_ != curViewportW_ || lastVsViewportH_ != curViewportH_ ||
      lastVsPanX_ != curPanX_ || lastVsPanY_ != curPanY_ ||
      lastVsOffsetX_ != 0.0f || lastVsOffsetY_ != 0.0f ||
      lastVsZoom_ != curZoom_) {
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    if (SUCCEEDED(context_->Map(vsCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
      VSConstants cb = {};
      cb.canvasSize[0] = curCanvasW_;
      cb.canvasSize[1] = curCanvasH_;
      cb.viewportSize[0] = curViewportW_;
      cb.viewportSize[1] = curViewportH_;
      cb.pan[0] = curPanX_;
      cb.pan[1] = curPanY_;
      cb.offsetPx[0] = 0.0f;
      cb.offsetPx[1] = 0.0f;
      cb.zoom = curZoom_;
      std::memcpy(mapped.pData, &cb, sizeof(cb));
      context_->Unmap(vsCb_.Get(), 0);
      lastVsCanvasW_ = curCanvasW_;
      lastVsCanvasH_ = curCanvasH_;
      lastVsViewportW_ = curViewportW_;
      lastVsViewportH_ = curViewportH_;
      lastVsPanX_ = curPanX_;
      lastVsPanY_ = curPanY_;
      lastVsOffsetX_ = 0.0f;
      lastVsOffsetY_ = 0.0f;
      lastVsZoom_ = curZoom_;
      vsCbValid_ = true;
    }
  }

  D3D11_MAPPED_SUBRESOURCE mapped = {};
  if (SUCCEEDED(context_->Map(psCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
    PSConstants cb = {};
    cb.opacity = opacity;
    cb.alphaCutoff = 0.01f;
    cb.useClip = useClip;
    cb.mode = mode;
    cb.blendMode = blendMode;
    cb.mulColor[0] = mulRgb[0];
    cb.mulColor[1] = mulRgb[1];
    cb.mulColor[2] = mulRgb[2];
    cb.mulColor[3] = useTint ? 1.0f : 0.0f;
    cb.scrColor[0] = scrRgb[0];
    cb.scrColor[1] = scrRgb[1];
    cb.scrColor[2] = scrRgb[2];
    cb.scrColor[3] = 0.0f;
    std::memcpy(mapped.pData, &cb, sizeof(cb));
    context_->Unmap(psCb_.Get(), 0);
    psCbValid_ = false;  // force procedural path refresh if mixed
  }

  if (srv != lastBoundSrv0_) {
    context_->PSSetShaderResources(0, 1, &srv);
    lastBoundSrv0_ = srv;
  }
  context_->DrawIndexed(db.indexCount, db.startIndex, static_cast<INT>(db.baseVertex));
}

void LangRigEngine::RenderMoc3Deformed(
    const ViewConfig& view,
    ID3D11RenderTargetView* targetRtv,
    uint32_t width,
    uint32_t height,
    bool cacheAuxTargets,
    bool isObsPass) {
  if (!device_ || !context_ || !targetRtv || width == 0 || height == 0 || !moc3Model_) return;

  AuxRenderTargets transientAux;
  AuxRenderTargets* activeAuxPtr = nullptr;
  ID3D11DepthStencilView* prevDsv = dsv_;
  ID3D11RenderTargetView* prevClipRtv = clipRtv_;
  ID3D11ShaderResourceView* prevClipSrv = clipSrv_;

  if (cacheAuxTargets) {
    if (!EnsureRenderTargets(width, height)) return;
    activeAuxPtr = &auxTargets_[activeAuxSlot_];
  } else {
    bool foundCached = false;
    for (auto& slot : auxTargets_) {
      if (slot.w == width && slot.h == height) {
        dsv_ = slot.dsv.Get();
        clipRtv_ = slot.clipRtv.Get();
        clipSrv_ = slot.clipSrv.Get();
        activeAuxPtr = &slot;
        foundCached = true;
        break;
      }
    }
    if (!foundCached) {
      if (!CreateAuxRenderTargets(width, height, transientAux)) return;
      dsv_ = nullptr;
      clipRtv_ = nullptr;
      clipSrv_ = nullptr;
      activeAuxPtr = &transientAux;
    }
  }

  struct AuxRestoreGuard {
    LangRigEngine* eng;
    ID3D11DepthStencilView* prevDsv;
    ID3D11RenderTargetView* prevClipRtv;
    ID3D11ShaderResourceView* prevClipSrv;
    bool active;
    ~AuxRestoreGuard() {
      if (!active || !eng) return;
      if (eng->context_) {
        ID3D11RenderTargetView* nullRtv = nullptr;
        eng->context_->OMSetRenderTargets(1, &nullRtv, nullptr);
        ID3D11ShaderResourceView* nullSrvs[3] = {nullptr, nullptr, nullptr};
        eng->context_->PSSetShaderResources(0, 3, nullSrvs);
      }
      eng->dsv_ = prevDsv;
      eng->clipRtv_ = prevClipRtv;
      eng->clipSrv_ = prevClipSrv;
    }
  } guard{this, prevDsv, prevClipRtv, prevClipSrv, !cacheAuxTargets};

  const float clearColor[4] = {
      view.transparentBg ? 0.0f : view.bgR,
      view.transparentBg ? 0.0f : view.bgG,
      view.transparentBg ? 0.0f : view.bgB,
      view.transparentBg ? 0.0f : 1.0f,
  };

  PostFxPipeline::ActivePass fxPass;
  postFx_.BeginSceneCapture(width, height, cacheAuxTargets, isObsPass, fxPass);
  ID3D11RenderTargetView* sceneRtv = fxPass.active ? fxPass.sceneRtv : targetRtv;

  const bool useCheckerBg = view.checkerboardBg && !isObsPass;
  if (fxPass.active) {
    static const float kTransparentClear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (useCheckerBg) {
      DrawCheckerboardBackdrop(targetRtv, width, height, view.checkerboardDark);
    } else if (!view.transparentBg) {
      context_->ClearRenderTargetView(targetRtv, clearColor);
    }
    context_->OMSetRenderTargets(1, &sceneRtv, nullptr);
    context_->ClearRenderTargetView(sceneRtv, kTransparentClear);
  } else {
    if (useCheckerBg) {
      DrawCheckerboardBackdrop(sceneRtv, width, height, view.checkerboardDark);
      context_->OMSetRenderTargets(1, &sceneRtv, nullptr);
    } else {
      context_->OMSetRenderTargets(1, &sceneRtv, nullptr);
      context_->ClearRenderTargetView(sceneRtv, clearColor);
    }
  }

  curCanvasW_ = manifest_.canvasWidth;
  curCanvasH_ = manifest_.canvasHeight;
  curViewportW_ = static_cast<float>(width);
  curViewportH_ = static_cast<float>(height);
  curViewportOffsetX_ = 0.0f;
  curViewportOffsetY_ = 0.0f;
  curZoom_ = view.zoom;
  curPanX_ = view.panX;
  curPanY_ = view.panY;
  vsCbValid_ = false;
  psCbValid_ = false;
  lastBoundSrv0_ = nullptr;

  if (sharedVbDirty_ && !sharedStagingPos_.empty() && sharedPosBuffer_) {
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    if (SUCCEEDED(context_->Map(sharedPosBuffer_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
      std::memcpy(mapped.pData, sharedStagingPos_.data(), sharedStagingPos_.size() * sizeof(float));
      context_->Unmap(sharedPosBuffer_.Get(), 0);
      sharedVbDirty_ = false;
    }
  }

  D3D11_VIEWPORT vp = {0.0f, 0.0f, curViewportW_, curViewportH_, 0.0f, 1.0f};
  context_->RSSetViewports(1, &vp);
  context_->RSSetState(rastState_.Get());
  context_->IASetInputLayout(inputLayout_.Get());
  ID3D11Buffer* vbPtrs[2] = {sharedPosBuffer_.Get(), sharedUvBuffer_.Get()};
  UINT vbStrides[2] = {sizeof(float) * 2, sizeof(float) * 2};
  UINT vbOffsets[2] = {0, 0};
  context_->IASetVertexBuffers(0, 2, vbPtrs, vbStrides, vbOffsets);
  context_->IASetIndexBuffer(sharedIndexBuffer_.Get(), DXGI_FORMAT_R32_UINT, 0);
  context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  context_->VSSetShader(vs_.Get(), nullptr, 0);
  context_->PSSetShader(ps_.Get(), nullptr, 0);
  ID3D11Buffer* vsCbPtr = vsCb_.Get();
  ID3D11Buffer* psCbPtr = psCb_.Get();
  context_->VSSetConstantBuffers(0, 1, &vsCbPtr);
  context_->PSSetConstantBuffers(1, 1, &psCbPtr);
  ID3D11SamplerState* sampPtr = samplerLinear_.Get();
  context_->PSSetSamplers(0, 1, &sampPtr);
  context_->OMSetDepthStencilState(dsDisabled_.Get(), 0);

  const float bf[4] = {1.0f, 1.0f, 1.0f, 1.0f};
  bool usingBlendPs = false;
  ID3D11BlendState* curBlend = blendPremul_.Get();
  context_->OMSetBlendState(curBlend, bf, 0xFFFFFFFF);

  auto setPipeline = [&](bool blendPs, ID3D11BlendState* bs) {
    if (usingBlendPs != blendPs) {
      context_->PSSetShader(blendPs ? psBlend_.Get() : ps_.Get(), nullptr, 0);
      usingBlendPs = blendPs;
    }
    if (curBlend != bs) {
      context_->OMSetBlendState(bs, bf, 0xFFFFFFFF);
      curBlend = bs;
    }
  };

  ComPtr<ID3D11Texture2D> sceneTexCached;
  D3D11_TEXTURE2D_DESC sceneTexDesc = {};
  bool sceneTexQueried = false;
  auto ensureSceneTex = [&]() -> ID3D11Texture2D* {
    if (!sceneTexQueried) {
      sceneTexQueried = true;
      ComPtr<ID3D11Resource> res;
      sceneRtv->GetResource(&res);
      if (res && SUCCEEDED(res.As(&sceneTexCached)) && sceneTexCached) {
        sceneTexCached->GetDesc(&sceneTexDesc);
      }
    }
    return sceneTexCached.Get();
  };

  const bool sceneIsTransparent = view.transparentBg || fxPass.active;
  const float kIdentityMul[3] = {1.0f, 1.0f, 1.0f};
  const float kIdentityScr[3] = {0.0f, 0.0f, 0.0f};
  ID3D11ShaderResourceView* nullSrv = nullptr;

  for (int m : moc3SortedDrawables_) {
    if (m < 0 || static_cast<size_t>(m) >= moc3Drawables_.size()) continue;
    const auto& db = moc3Drawables_[static_cast<size_t>(m)];
    if (db.indexCount == 0 || db.textureIndex < 0 ||
        static_cast<size_t>(db.textureIndex) >= moc3Textures_.size()) {
      continue;
    }
    if ((moc3Model_->GetDrawableDynamicFlag(m) & moc3_native::kDynIsVisible) == 0) continue;

    float opacity = moc3Model_->GetDrawableOpacity(m);
    if (static_cast<size_t>(m) < parts_.size()) {
      if (!parts_[static_cast<size_t>(m)].meta.visible) continue;
      opacity *= parts_[static_cast<size_t>(m)].meta.opacity;
    }
    if (opacity <= 0.002f) continue;

    // 1. Render clipping mask union into clipRtv_ if this ArtMesh is masked
    float useClip = 0.0f;
    if (!db.maskIndices.empty() && EnsureAuxClip(*activeAuxPtr)) {
      clipRtv_ = activeAuxPtr->clipRtv.Get();
      clipSrv_ = activeAuxPtr->clipSrv.Get();

      context_->PSSetShaderResources(1, 1, &nullSrv);
      context_->OMSetRenderTargets(1, &clipRtv_, nullptr);
      static const float kZero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
      context_->ClearRenderTargetView(clipRtv_, kZero);
      setPipeline(false, blendPremul_.Get());

      for (int maskIdx : db.maskIndices) {
        if (maskIdx < 0 || static_cast<size_t>(maskIdx) >= moc3Drawables_.size()) continue;
        const auto& mdb = moc3Drawables_[static_cast<size_t>(maskIdx)];
        if (mdb.indexCount == 0 || mdb.textureIndex < 0 ||
            static_cast<size_t>(mdb.textureIndex) >= moc3Textures_.size()) {
          continue;
        }
        ID3D11ShaderResourceView* maskSrv = moc3Textures_[static_cast<size_t>(mdb.textureIndex)].srv.Get();
        DrawMoc3MeshRaw(mdb, maskSrv, 1.0f, /*mode=*/4, 0.0f, 0, kIdentityMul, kIdentityScr, false);
      }

      context_->OMSetRenderTargets(1, &sceneRtv, nullptr);
      context_->PSSetShaderResources(1, 1, &clipSrv_);
      useClip = ((db.constantFlags & moc3_native::kFlagIsInvertedMask) != 0) ? -1.0f : 1.0f;
    }

    // 2. Multiply / Screen color tinting (Cubism 4.2+ / 5.x)
    const auto mc = moc3Model_->GetDrawableMultiplyColor(m);
    const auto sc = moc3Model_->GetDrawableScreenColor(m);
    const float mulRgb[3] = {mc.X, mc.Y, mc.Z};
    const float scrRgb[3] = {sc.X, sc.Y, sc.Z};
    const bool useTint =
        std::fabs(mc.X - 1.0f) > 1e-3f || std::fabs(mc.Y - 1.0f) > 1e-3f || std::fabs(mc.Z - 1.0f) > 1e-3f ||
        std::fabs(sc.X) > 1e-3f || std::fabs(sc.Y) > 1e-3f || std::fabs(sc.Z) > 1e-3f;

    ID3D11ShaderResourceView* srv = moc3Textures_[static_cast<size_t>(db.textureIndex)].srv.Get();
    const LayerBlendMode bm = MapMoc3BlendMode(db.constantFlags, db.extendedBlendMode);

    if (bm == LayerBlendMode::Normal) {
      setPipeline(false, blendPremul_.Get());
      DrawMoc3MeshRaw(db, srv, opacity, 0, useClip, 0, mulRgb, scrRgb, useTint);
    } else if (bm == LayerBlendMode::LinearDodge && blendAdditive_) {
      // Exact Cubism Additive (hardware premultiplied ONE + ONE, zero backdrop copy!)
      setPipeline(false, blendAdditive_.Get());
      DrawMoc3MeshRaw(db, srv, opacity, 0, useClip, 0, mulRgb, scrRgb, useTint);
    } else if (bm == LayerBlendMode::Multiply && !sceneIsTransparent && blendMultiply_) {
      setPipeline(false, blendMultiply_.Get());
      DrawMoc3MeshRaw(db, srv, opacity, 0, useClip, 0, mulRgb, scrRgb, useTint);
    } else if (bm == LayerBlendMode::Screen && blendScreen_) {
      setPipeline(false, blendScreen_.Get());
      DrawMoc3MeshRaw(db, srv, opacity, 0, useClip, 0, mulRgb, scrRgb, useTint);
    } else {
      // Full exact Photoshop/Cubism blend mode via tight screen-space backdrop copy
      ID3D11Texture2D* sceneTex = ensureSceneTex();
      const uint32_t bdW = std::max(activeAuxPtr->w, sceneTexDesc.Width);
      const uint32_t bdH = std::max(activeAuxPtr->h, sceneTexDesc.Height);
      if (psBlend_ && blendReplace_ && sceneTex && sceneTexDesc.SampleDesc.Count == 1 &&
          EnsureBackdropTarget(*activeAuxPtr, bdW, bdH, sceneTexDesc.Format)) {
        context_->PSSetShaderResources(2, 1, &nullSrv);
        context_->CopyResource(activeAuxPtr->backdropTex.Get(), sceneTex);
        setPipeline(true, blendReplace_.Get());
        ID3D11ShaderResourceView* bdSrv = activeAuxPtr->backdropSrv.Get();
        context_->PSSetShaderResources(2, 1, &bdSrv);
        DrawMoc3MeshRaw(db, srv, opacity, 0, useClip, static_cast<int>(bm), mulRgb, scrRgb, useTint);
        context_->PSSetShaderResources(2, 1, &nullSrv);
      } else {
        setPipeline(false, blendPremul_.Get());
        DrawMoc3MeshRaw(db, srv, opacity, 0, useClip, 0, mulRgb, scrRgb, useTint);
      }
    }

    if (useClip != 0.0f) {
      context_->PSSetShaderResources(1, 1, &nullSrv);
    }
  }

  // Optional mesh wireframe debug overlay
  if (view.showMeshWireframe && sharedWireIndexBuffer_) {
    D3D11_BUFFER_DESC wDesc = {};
    sharedWireIndexBuffer_->GetDesc(&wDesc);
    const UINT wireCount = wDesc.ByteWidth / sizeof(uint32_t);
    if (wireCount > 0) {
      setPipeline(false, blendWire_.Get());
      context_->IASetIndexBuffer(sharedWireIndexBuffer_.Get(), DXGI_FORMAT_R32_UINT, 0);
      context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
      D3D11_MAPPED_SUBRESOURCE mapped = {};
      if (SUCCEEDED(context_->Map(psCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        PSConstants cb = {};
        cb.opacity = 1.0f;
        cb.mode = 1;
        std::memcpy(mapped.pData, &cb, sizeof(cb));
        context_->Unmap(psCb_.Get(), 0);
      }
      context_->DrawIndexed(wireCount, 0, 0);
      context_->IASetIndexBuffer(sharedIndexBuffer_.Get(), DXGI_FORMAT_R32_UINT, 0);
      context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    }
  }

  ID3D11ShaderResourceView* nullSrvs[3] = {nullptr, nullptr, nullptr};
  context_->PSSetShaderResources(0, 3, nullSrvs);
  lastBoundSrv0_ = nullptr;

  if (fxPass.active) {
    postFx_.EndAndComposite(fxPass, targetRtv, view.transparentBg, static_cast<float>(elapsedSec_));
  }
}

}  // namespace langrig
