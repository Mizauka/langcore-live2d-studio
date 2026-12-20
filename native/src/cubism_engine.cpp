#include "cubism_engine.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>

#include "CubismDefaultParameterId.hpp"
#include "CubismModelSettingJson.hpp"
#include "Effect/CubismBreath.hpp"
#include "Effect/CubismEyeBlink.hpp"
#include "Effect/CubismPose.hpp"
#include "Id/CubismIdManager.hpp"
#include "Math/CubismMatrix44.hpp"
#include "Model/CubismUserModel.hpp"
#include "Motion/CubismExpressionMotion.hpp"
#include "Physics/CubismPhysics.hpp"
#include "Rendering/D3D11/CubismRenderer_D3D11.hpp"
#include "Utils/CubismString.hpp"

#include "core_loader/cubism_core_loader.hpp"
#include "d3d11_texture_loader.hpp"

namespace fs = std::filesystem;

namespace qitide {

namespace {

std::filesystem::path g_shaderBaseDir;

std::string PathToUtf8(const fs::path& p) {
  const std::wstring w = p.wstring();
  if (w.empty()) return {};
  int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  if (len <= 0) return {};
  std::string out(static_cast<size_t>(len), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
  return out;
}

bool ReadAllBytes(const fs::path& p, std::vector<uint8_t>& outBytes) {
  std::error_code ec;
  if (!fs::is_regular_file(p, ec)) return false;
  std::ifstream ifs(p, std::ios::binary | std::ios::ate);
  if (!ifs) return false;
  const auto sz = ifs.tellg();
  if (sz <= 0) return false;
  outBytes.resize(static_cast<size_t>(sz));
  ifs.seekg(0, std::ios::beg);
  return static_cast<bool>(ifs.read(reinterpret_cast<char*>(outBytes.data()), sz));
}

/** Converts studio snake_case part id (`maid_apron`) into vts-kit toggle parameter (`ParamShowMaidApron`). */
std::string ToShowParamId(const std::string& partId) {
  std::string out = "ParamShow";
  bool capNext = true;
  for (char ch : partId) {
    if (std::isalnum(static_cast<unsigned char>(ch))) {
      out.push_back(capNext ? static_cast<char>(std::toupper(static_cast<unsigned char>(ch))) : ch);
      capNext = false;
    } else {
      capNext = true;
    }
  }
  if (out.size() > 60) out.resize(60);
  return out;
}

void StepEarTwitchSpring(
    float dt,
    float& angle,
    float& vel,
    float& timer,
    float amp) {
  float drive = 0.0f;
  if (timer > 0.0f) {
    if (timer < 0.065f) drive = 220.0f * amp;
    else if (timer < 0.135f) drive = -175.0f * amp;
    else if (timer < 0.195f) drive = 115.0f * amp;
    timer += dt;
    if (timer >= 0.22f) timer = 0.0f;
  }
  if (timer == 0.0f && std::fabs(angle) < 1e-4f && std::fabs(vel) < 1e-4f) {
    angle = 0.0f;
    vel = 0.0f;
    return;
  }
  // Progressive soft-limit cushion (matches physics.ts smooth ear spring, zero wall snap)
  const float earKnee = 1.5f;
  const float earOver = angle > earKnee ? (angle - earKnee) : (angle < -earKnee ? (angle + earKnee) : 0.0f);
  float limitForce = 0.0f;
  float damp = 8.8f;
  if (earOver != 0.0f) {
    const float u = std::min(1.0f, std::fabs(earOver) / 0.7f);
    const float effK = 165.0f * 4.5f * u;
    limitForce = -earOver * effK;
    const float crit = 2.0f * std::sqrt(165.0f + effK);
    damp = std::max(damp, crit - std::max(0.0f, 2.0f * std::sqrt(165.0f) - damp) * (1.0f - u));
  }
  const float accel = -165.0f * angle + drive + limitForce;
  vel = (vel + accel * dt) * std::exp(-damp * dt);
  angle = std::clamp(angle + vel * dt, -2.6f, 2.6f);
}

}  // namespace

class QiTideCubismModel final : public Csm::CubismUserModel {
 public:
  QiTideCubismModel() = default;
  ~QiTideCubismModel() override {
    ReleaseMotionsAndExpressions();
    DeleteRenderer();
    if (_modelSetting) {
      CSM_DELETE(_modelSetting);
      _modelSetting = nullptr;
    }
  }

  bool LoadFromModel3Json(
      ID3D11Device* device,
      ID3D11DeviceContext* context,
      const fs::path& model3Path,
      uint32_t viewW,
      uint32_t viewH,
      std::string* outError) {
    modelHomeDir_ = model3Path.parent_path();
    modelName_ = model3Path.stem().string();
    const std::string suffix = ".model3";
    if (modelName_.size() > suffix.size() &&
        modelName_.compare(modelName_.size() - suffix.size(), suffix.size(), suffix) == 0) {
      modelName_.erase(modelName_.size() - suffix.size());
    }

    std::vector<uint8_t> settingBytes;
    if (!ReadAllBytes(model3Path, settingBytes)) {
      if (outError) *outError = "Cannot read model3.json: " + PathToUtf8(model3Path);
      return false;
    }

    _modelSetting = CSM_NEW Csm::CubismModelSettingJson(
        settingBytes.data(), static_cast<Csm::csmSizeInt>(settingBytes.size()));

    // 1. Load .moc3
    const char* mocFile = _modelSetting->GetModelFileName();
    if (!mocFile || mocFile[0] == '\0') {
      if (outError) *outError = "model3.json has no Moc file reference.";
      return false;
    }
    std::vector<uint8_t> mocBytes;
    if (!ReadAllBytes(modelHomeDir_ / fs::u8path(mocFile), mocBytes)) {
      if (outError) *outError = std::string("Cannot read .moc3 file: ") + mocFile;
      return false;
    }
    LoadModel(mocBytes.data(), static_cast<Csm::csmSizeInt>(mocBytes.size()), true);
    if (!_model) {
      if (outError) *outError = "Live2DCubismCore failed to revive .moc3 model.";
      return false;
    }

    // Cache available parameter & part IDs for fast Studio <-> Cubism bridging
    auto* idMgr = Csm::CubismFramework::GetIdManager();
    const int paramCount = _model->GetParameterCount();
    paramNames_.reserve(static_cast<size_t>(paramCount));
    for (int i = 0; i < paramCount; ++i) {
      Csm::CubismIdHandle pid = _model->GetParameterId(static_cast<Csm::csmUint32>(i));
      std::string name(pid->GetString().GetRawString());
      paramNames_.push_back(name);
      knownParams_[name] = i;

      const bool endsWithY = !name.empty() && name.back() == 'Y';
      if (name.rfind("ParamEar", 0) == 0 && name != "ParamEarL" && name != "ParamEarR" &&
          name != "ParamEarTwitchL" && name != "ParamEarTwitchR") {
        const bool isLeft = (name.find("HeadFinL") != std::string::npos || name.find("EarL") != std::string::npos);
        const bool isRight = (name.find("HeadFinR") != std::string::npos || name.find("EarR") != std::string::npos);
        if (isLeft) {
          (endsWithY ? earLeftBounceIndices_ : earLeftBendIndices_).push_back(i);
        } else if (isRight) {
          (endsWithY ? earRightBounceIndices_ : earRightBendIndices_).push_back(i);
        }
      } else if (name.rfind("ParamAnimalTail", 0) == 0) {
        (endsWithY ? tailBounceIndices_ : tailBendIndices_).push_back(i);
      }
    }
    const int partCount = _model->GetPartCount();
    for (int i = 0; i < partCount; ++i) {
      Csm::CubismIdHandle partId = _model->GetPartId(static_cast<Csm::csmUint32>(i));
      knownParts_[partId->GetString().GetRawString()] = i;
    }

    // 2. Load expressions from model3.json + scan *.exp3.json & expressions/*.exp3.json
    const int expCount = _modelSetting->GetExpressionCount();
    for (int i = 0; i < expCount; ++i) {
      const char* name = _modelSetting->GetExpressionName(i);
      const char* relFile = _modelSetting->GetExpressionFileName(i);
      if (!name || !relFile || relFile[0] == '\0') continue;
      fs::path expPath = modelHomeDir_ / fs::u8path(relFile);
      LoadSingleExpression(name, expPath);
      // Also register studio_<id> alias (e.g. "qitide.studio_happy.exp3.json" -> "happy")
      std::string fn = expPath.filename().string();
      const std::string ext = ".exp3.json";
      if (fn.size() > ext.size() && fn.compare(fn.size() - ext.size(), ext.size(), ext) == 0) {
        std::string stem = fn.substr(0, fn.size() - ext.size());
        const std::string marker = "studio_";
        const auto pos = stem.find(marker);
        if (pos != std::string::npos && pos + marker.size() < stem.size()) {
          std::string studioId = stem.substr(pos + marker.size());
          if (expressions_.find(studioId) == expressions_.end()) {
            LoadSingleExpression(studioId, expPath);
          }
        } else if (expressions_.find(stem) == expressions_.end()) {
          LoadSingleExpression(stem, expPath);
        }
      }
    }
    std::error_code ec;
    const fs::path expDir = modelHomeDir_ / "expressions";
    if (fs::is_directory(expDir, ec)) {
      for (const auto& entry : fs::directory_iterator(expDir, ec)) {
        if (!entry.is_regular_file()) continue;
        std::string fn = entry.path().filename().string();
        const std::string ext = ".exp3.json";
        if (fn.size() > ext.size() && fn.compare(fn.size() - ext.size(), ext.size(), ext) == 0) {
          std::string id = fn.substr(0, fn.size() - ext.size());
          if (expressions_.find(id) == expressions_.end()) {
            LoadSingleExpression(id, entry.path());
          }
        }
      }
    }

    // 3. Load Physics (.physics3.json)
    const char* physFile = _modelSetting->GetPhysicsFileName();
    if (physFile && physFile[0] != '\0') {
      std::vector<uint8_t> physBytes;
      if (ReadAllBytes(modelHomeDir_ / fs::u8path(physFile), physBytes)) {
        LoadPhysics(physBytes.data(), static_cast<Csm::csmSizeInt>(physBytes.size()));
      }
    }

    // 4. Load Pose (.pose3.json) & UserData
    const char* poseFile = _modelSetting->GetPoseFileName();
    if (poseFile && poseFile[0] != '\0') {
      std::vector<uint8_t> poseBytes;
      if (ReadAllBytes(modelHomeDir_ / fs::u8path(poseFile), poseBytes)) {
        LoadPose(poseBytes.data(), static_cast<Csm::csmSizeInt>(poseBytes.size()));
      }
    }
    const char* userDataFile = _modelSetting->GetUserDataFile();
    if (userDataFile && userDataFile[0] != '\0') {
      std::vector<uint8_t> udBytes;
      if (ReadAllBytes(modelHomeDir_ / fs::u8path(userDataFile), udBytes)) {
        LoadUserData(udBytes.data(), static_cast<Csm::csmSizeInt>(udBytes.size()));
      }
    }

    // 5. Setup EyeBlink & Breath
    if (_modelSetting->GetEyeBlinkParameterCount() > 0) {
      _eyeBlink = Csm::CubismEyeBlink::Create(_modelSetting);
    } else {
      _eyeBlink = Csm::CubismEyeBlink::Create();
      Csm::csmVector<Csm::CubismIdHandle> blinkIds;
      blinkIds.PushBack(idMgr->GetId(Csm::DefaultParameterId::ParamEyeLOpen));
      blinkIds.PushBack(idMgr->GetId(Csm::DefaultParameterId::ParamEyeROpen));
      _eyeBlink->SetParameterIds(blinkIds);
    }

    _breath = Csm::CubismBreath::Create();
    Csm::csmVector<Csm::CubismBreath::BreathParameterData> breathParams;
    breathParams.PushBack(Csm::CubismBreath::BreathParameterData(idMgr->GetId(Csm::DefaultParameterId::ParamAngleX), 0.0f, 4.0f, 6.5345f, 0.25f));
    breathParams.PushBack(Csm::CubismBreath::BreathParameterData(idMgr->GetId(Csm::DefaultParameterId::ParamAngleY), 0.0f, 2.5f, 3.5345f, 0.25f));
    breathParams.PushBack(Csm::CubismBreath::BreathParameterData(idMgr->GetId(Csm::DefaultParameterId::ParamAngleZ), 0.0f, 3.5f, 5.5345f, 0.25f));
    breathParams.PushBack(Csm::CubismBreath::BreathParameterData(idMgr->GetId(Csm::DefaultParameterId::ParamBodyAngleX), 0.0f, 2.0f, 15.5345f, 0.25f));
    breathParams.PushBack(Csm::CubismBreath::BreathParameterData(idMgr->GetId(Csm::DefaultParameterId::ParamBreath), 0.5f, 0.5f, 3.2345f, 0.85f));
    _breath->SetParameters(breathParams);

    // Layout metadata from model3.json if present
    Csm::csmMap<Csm::csmString, Csm::csmFloat32> layout;
    _modelSetting->GetLayoutMap(layout);
    _modelMatrix->SetupFromLayout(layout);

    _model->SaveParameters();

    // 6. Initialize Direct3D 11 Renderer & Premultiplied WIC Textures
    Csm::Rendering::CubismRenderer_D3D11::SetConstantSettings(2, device);
    CreateRenderer(std::max(1u, viewW), std::max(1u, viewH));
    auto* d3dRenderer = GetRenderer<Csm::Rendering::CubismRenderer_D3D11>();
    if (!d3dRenderer) {
      if (outError) *outError = "Failed to initialize CubismRenderer_D3D11.";
      return false;
    }

    const int texCount = _modelSetting->GetTextureCount();
    textures_.resize(static_cast<size_t>(std::max(0, texCount)));
    for (int i = 0; i < texCount; ++i) {
      const char* texRel = _modelSetting->GetTextureFileName(i);
      if (!texRel || texRel[0] == '\0') continue;
      fs::path texPath = modelHomeDir_ / fs::u8path(texRel);
      if (!LoadPremultipliedTextureD3D11(device, context, texPath, textures_[static_cast<size_t>(i)])) {
        if (outError) *outError = "Failed to decode texture via WIC D3D11: " + PathToUtf8(texPath);
        return false;
      }
      d3dRenderer->BindTexture(static_cast<Csm::csmUint32>(i), textures_[static_cast<size_t>(i)].srv.Get());
    }
    d3dRenderer->IsPremultipliedAlpha(true);

    IsInitialized(true);
    IsUpdating(false);
    return true;
  }

  void SetExpressionById(const std::string& expId) {
    if (!_expressionManager) return;
    if (expId.empty() || expId == "default" || expId == "neutral") {
      _expressionManager->StopAllMotions();
      activeExpressionId_.clear();
      return;
    }
    auto it = expressions_.find(expId);
    if (it == expressions_.end()) {
      // Case-insensitive match
      for (const auto& [k, motion] : expressions_) {
        if (_stricmp(k.c_str(), expId.c_str()) == 0) {
          _expressionManager->StartMotion(motion, false);
          activeExpressionId_ = k;
          return;
        }
      }
      return;
    }
    _expressionManager->StartMotion(it->second, false);
    activeExpressionId_ = expId;
  }

  void ResetPhysicsState() {
    if (_physics && _model) {
      _physics->Reset();
    }
    hasPrevPose_ = false;
    earBounceL_ = earBounceVL_ = 0.0f;
    earBounceR_ = earBounceVR_ = 0.0f;
    tailInertia_ = tailInertiaV_ = 0.0f;
  }

  void UpdateFrame(
      float dt,
      const std::unordered_map<std::string, float>& uiParams,
      const std::unordered_map<std::string, float>& vtsParams,
      bool vtsActive,
      const std::unordered_map<std::string, std::pair<bool, float>>& partStates,
      const NativePhysicsConfig& physCfg,
      float earTwitchL,
      float earTwitchR,
      float tailSwayAdd,
      float elapsedSec) {
    if (!_model) return;
    auto* idMgr = Csm::CubismFramework::GetIdManager();

    _model->LoadParameters();
    if (_motionManager && !_motionManager->IsFinished()) {
      _motionManager->UpdateMotion(_model, dt);
    }
    _model->SaveParameters();

    auto applyParam = [&](const std::string& key, float val) {
      auto it = knownParams_.find(key);
      if (it != knownParams_.end()) {
        _model->SetParameterValue(it->second, val);
      } else {
        _model->SetParameterValue(idMgr->GetId(key.c_str()), val);
      }
    };

    // 1. Studio React UI parameters (sliders, presets, cursor gaze, webcam, ear/tail controls)
    for (const auto& [k, v] : uiParams) {
      if (std::isfinite(v)) {
        applyParam(k, v);
      }
    }

    // 2. Native C++ iPhone VTS UDP overrides (when actively streaming)
    if (vtsActive) {
      for (const auto& [k, v] : vtsParams) {
        if (std::isfinite(v)) {
          applyParam(k, v);
        }
      }
    }

    // 3. Independent Ear & Tail controls (direct parameter + graceful fallback for auto-converted moc3)
    const auto getParam = [&](const char* k, float def = 0.0f) -> float {
      if (vtsActive) {
        auto iv = vtsParams.find(k);
        if (iv != vtsParams.end() && std::isfinite(iv->second)) return iv->second;
      }
      auto iu = uiParams.find(k);
      if (iu != uiParams.end() && std::isfinite(iu->second)) return iu->second;
      return def;
    };

    const float earL = getParam("ParamEarL", 0.0f);
    const float earR = getParam("ParamEarR", 0.0f);
    const float effTwitchL = 1.2f * std::tanh(earTwitchL / 1.2f);
    const float effTwitchR = 1.2f * std::tanh(earTwitchR / 1.2f);
    const bool hasDedicatedEars = knownParams_.count("ParamEarL") && knownParams_.count("ParamEarR");

    // Smooth soft-limited organic head-motion ear bounce spring (never snaps or collapses ears!)
    const float curAngleX = getParam("ParamAngleX", 0.0f);
    const float curAngleY = getParam("ParamAngleY", 0.0f);
    const float curAngleZ = getParam("ParamAngleZ", 0.0f);
    const float curBodyX = getParam("ParamBodyAngleX", 0.0f);
    const float curBodyZ = getParam("ParamBodyAngleZ", 0.0f);
    float earSpringAddL = 0.0f;
    float earSpringAddR = 0.0f;
    float tailInertiaAdd = 0.0f;
    if (physCfg.enabled) {
      const float stepDt = std::clamp(dt, 0.001f, 0.033f);
      if (hasPrevPose_) {
        const float dAngleY = (curAngleY - prevAngleY_) / stepDt;
        const float dAngleZ = (curAngleZ - prevAngleZ_) / stepDt;
        const float dAngleX = (curAngleX - prevAngleX_) / stepDt;
        const float dBodyX = (curBodyX - prevBodyX_) / stepDt;
        const float dBodyZ = (curBodyZ - prevBodyZ_) / stepDt;
        const float earDriveL = std::clamp(-dAngleY * 0.0022f - dAngleZ * 0.0025f - dAngleX * 0.0008f, -1.2f, 1.2f);
        const float earDriveR = std::clamp(-dAngleY * 0.0022f + dAngleZ * 0.0025f + dAngleX * 0.0008f, -1.2f, 1.2f);
        earBounceVL_ += (earDriveL - 26.0f * earBounceL_ - 7.5f * earBounceVL_) * stepDt;
        earBounceL_ += earBounceVL_ * stepDt;
        earBounceVR_ += (earDriveR - 26.0f * earBounceR_ - 7.5f * earBounceVR_) * stepDt;
        earBounceR_ += earBounceVR_ * stepDt;

        const float tailDrive = std::clamp(-dBodyX * 0.006f - dBodyZ * 0.006f - dAngleX * 0.0010f, -1.5f, 1.5f);
        tailInertiaV_ += (tailDrive - 14.0f * tailInertia_ - 5.0f * tailInertiaV_) * stepDt;
        tailInertia_ += tailInertiaV_ * stepDt;
      }
      prevAngleX_ = curAngleX;
      prevAngleY_ = curAngleY;
      prevAngleZ_ = curAngleZ;
      prevBodyX_ = curBodyX;
      prevBodyZ_ = curBodyZ;
      hasPrevPose_ = true;

      const float earScale = std::clamp(physCfg.earBounce, 0.0f, 1.5f);
      earSpringAddL = 0.14f * std::tanh(earBounceL_ / 0.14f) * earScale;
      earSpringAddR = 0.14f * std::tanh(earBounceR_ / 0.14f) * earScale;
      const float idleTailBreeze = std::sin(elapsedSec * 1.15f) * 0.06f + std::sin(elapsedSec * 2.05f + 0.7f) * 0.025f;
      tailInertiaAdd = (0.24f * std::tanh(tailInertia_ / 0.24f) + idleTailBreeze) * earScale;
    }

    applyParam("ParamEarL", std::clamp(earL - effTwitchL * 0.62f + earSpringAddL, -1.0f, 1.0f));
    applyParam("ParamEarR", std::clamp(earR - effTwitchR * 0.62f + earSpringAddR, -1.0f, 1.0f));
    applyParam("ParamEarTwitchL", effTwitchL);
    applyParam("ParamEarTwitchR", effTwitchR);

    // Also feed standard animal-ear / headgear Cubism parameters if generated by PSD2Live / Cubism Editor
    if (knownParams_.count("ParamAnimalEarL")) applyParam("ParamAnimalEarL", std::clamp(earL + effTwitchL * 0.8f, -1.0f, 1.0f));
    if (knownParams_.count("ParamAnimalEarR")) applyParam("ParamAnimalEarR", std::clamp(earR + effTwitchR * 0.8f, -1.0f, 1.0f));
    if (knownParams_.count("ParamEarAngleL")) applyParam("ParamEarAngleL", std::clamp(earL + effTwitchL * 0.8f, -1.0f, 1.0f));
    if (knownParams_.count("ParamEarAngleR")) applyParam("ParamEarAngleR", std::clamp(earR + effTwitchR * 0.8f, -1.0f, 1.0f));

    const float tailSideTarget = std::clamp(getParam("ParamTailSide", 0.0f), -1.0f, 1.0f);
    const float tailSideAlpha = 1.0f - std::exp(-9.0f * std::clamp(dt, 0.001f, 0.05f));
    tailSideSmooth_ += (tailSideTarget - tailSideSmooth_) * tailSideAlpha;
    if (std::fabs(tailSideTarget - tailSideSmooth_) < 1e-3f) tailSideSmooth_ = tailSideTarget;

    const float tailPos = std::clamp(getParam("ParamTailPos", 0.0f), -1.0f, 1.0f);
    const float tailHeight = std::clamp(getParam("ParamTailHeight", 0.0f), -1.0f, 1.0f);
    const bool hasDedicatedTail =
        knownParams_.count("ParamTailSide") &&
        knownParams_.count("ParamTailPos") &&
        knownParams_.count("ParamTailHeight") &&
        knownParams_.count("ParamTailSway");
    applyParam("ParamTailSide", tailSideSmooth_);
    applyParam("ParamTailPos", tailPos);
    applyParam("ParamTailHeight", tailHeight);
    const float swayOnly = 1.18f * std::tanh((tailSwayAdd + tailInertiaAdd) / 1.18f);
    const float combinedTail = hasDedicatedTail ? swayOnly : std::clamp(tailPos * 0.55f + tailSwayAdd, -1.25f, 1.25f);
    applyParam("ParamTailSway", combinedTail);
    if (knownParams_.count("ParamTail")) applyParam("ParamTail", std::clamp(combinedTail, -1.0f, 1.0f));
    if (knownParams_.count("ParamTailAngle")) applyParam("ParamTailAngle", std::clamp(combinedTail * 30.0f, -30.0f, 30.0f));

    // Pout size & mouth/arm/body bridge helpers used by vts-kit converted models
    const float openY = std::clamp(getParam("ParamMouthOpenY", 0.0f), 0.0f, 1.0f);
    const float rawFunnel = std::clamp(getParam("ParamMouthFunnel", 0.0f), 0.0f, 1.0f);
    const float rawPucker = std::clamp(getParam("ParamMouthPucker", 0.0f), 0.0f, 1.0f);
    if (knownParams_.count("ParamMouthFunnel")) {
      // Soften funnel vertical elongation so open "O" mouth keeps cute rounded WebGL proportions instead of a tall narrow bean
      applyParam("ParamMouthFunnel", rawFunnel * 0.58f);
    }
    if (knownParams_.count("ParamMouthPoutSize")) {
      const float pucker = std::max(rawPucker, rawFunnel);
      applyParam("ParamMouthPoutSize", std::clamp(0.45f + pucker * 0.55f, 0.0f, 1.0f));
    }
    if (knownParams_.count("ParamMouthPuckerWiden")) {
      const float form = getParam("ParamMouthForm", 0.0f);
      // Avoid double-crushing open "O" mouth width when ParamMouthFunnel is already active
      const float openFade = 1.0f - std::clamp(openY * 1.15f, 0.0f, 1.0f);
      applyParam("ParamMouthPuckerWiden", std::clamp(-rawPucker * 0.40f * openFade + std::max(0.0f, form) * 0.35f, -1.0f, 1.0f));
    }
    if (knownParams_.count("ParamMouthPressLipOpen")) {
      applyParam("ParamMouthPressLipOpen", std::clamp(-getParam("ParamMouthPress", 0.0f), -1.0f, 1.0f));
    }
    if (knownParams_.count("ParamArmLSwing")) {
      applyParam("ParamArmLSwing", std::clamp(getParam("ParamArmL", 0.0f), -1.0f, 1.0f));
    }
    if (knownParams_.count("ParamArmRSwing")) {
      applyParam("ParamArmRSwing", std::clamp(getParam("ParamArmR", 0.0f), -1.0f, 1.0f));
    }
    if (knownParams_.count("ParamBodyLean")) {
      applyParam("ParamBodyLean", std::clamp(getParam("ParamBodyPosZ", 0.0f) * 10.0f, -10.0f, 10.0f));
    }

    // 4. Part visibility & outfit accessory toggles (`ParamShow*` + Cubism Part Opacity)
    for (const auto& [partId, state] : partStates) {
      const bool vis = state.first;
      const float alpha = vis ? std::clamp(state.second, 0.0f, 1.0f) : 0.0f;
      const std::string showParam = ToShowParamId(partId);
      if (knownParams_.count(showParam)) {
        applyParam(showParam, alpha);
      }
      auto pit = knownParts_.find(partId);
      if (pit != knownParts_.end()) {
        _model->SetPartOpacity(pit->second, alpha);
      }
      const std::string partPrefix = "Part" + partId;
      auto pit2 = knownParts_.find(partPrefix);
      if (pit2 != knownParts_.end()) {
        _model->SetPartOpacity(pit2->second, alpha);
      }
    }

    // 5. Auto-Blink (only when enabled and not actively driven by live VTS face tracking)
    if (physCfg.autoBlink && !vtsActive && _eyeBlink) {
      _eyeBlink->SetBlinkingInterval(std::max(1.2f, physCfg.blinkInterval));
      _eyeBlink->UpdateParameters(_model, dt);
    }

    // 6. Expressions (.exp3.json additive blend during live VTS tracking or standalone model view;
    //    when React UI streams params:frame in manual/cursor/demo mode, React already tweens preset params)
    if (_expressionManager && (vtsActive || uiParams.empty())) {
      _expressionManager->UpdateMotion(_model, dt);
    }

    // 7. Breathing
    if (physCfg.breathEnabled && _breath) {
      _breath->UpdateParameters(_model, dt * std::clamp(physCfg.breathSpeed, 0.2f, 3.0f));
    }

    // 8. Native CubismPhysics3 C++ Evaluation (keep idle wind ultra-subtle so garments never drift sideways)
    if (physCfg.enabled && _physics) {
      Csm::CubismPhysics::Options opts;
      const float breeze = std::sin(elapsedSec * 1.35f) * 0.012f + std::sin(elapsedSec * 2.4f) * 0.005f;
      opts.Gravity.X = 0.0f;
      opts.Gravity.Y = -1.0f;
      opts.Wind.X = breeze * std::clamp(physCfg.clothIntensity, 0.0f, 1.5f);
      opts.Wind.Y = 0.0f;
      _physics->SetOptions(opts);
      _physics->Evaluate(_model, dt);
    }

    // 8b. Fallback for legacy auto-converted moc3 without dedicated ParamEarL/R or ParamTail* warps
    auto addClampedByIndex = [&](int idx, float delta) {
      if (std::fabs(delta) < 1e-4f) return;
      const float cur = _model->GetParameterValue(idx);
      const float lo = _model->GetParameterMinimumValue(idx);
      const float hi = _model->GetParameterMaximumValue(idx);
      _model->SetParameterValue(idx, std::clamp(cur + delta, lo, hi));
    };
    if (!hasDedicatedEars) {
      const float earBendAddL = earL * 0.75f + effTwitchL * 0.85f;
      const float earBounceAddL = 0.45f * earL + std::fabs(effTwitchL) * 0.30f;
      for (int idx : earLeftBendIndices_) addClampedByIndex(idx, earBendAddL);
      for (int idx : earLeftBounceIndices_) addClampedByIndex(idx, earBounceAddL);

      const float earBendAddR = earR * 0.75f + effTwitchR * 0.85f;
      const float earBounceAddR = 0.45f * earR + std::fabs(effTwitchR) * 0.30f;
      for (int idx : earRightBendIndices_) addClampedByIndex(idx, earBendAddR);
      for (int idx : earRightBounceIndices_) addClampedByIndex(idx, earBounceAddR);
    }

    if (!hasDedicatedTail) {
      const float tailBendAdd = combinedTail * 0.90f + tailSideSmooth_ * 0.65f;
      const float tailBounceAdd = tailHeight * 0.85f;
      for (int idx : tailBendIndices_) addClampedByIndex(idx, tailBendAdd);
      for (int idx : tailBounceIndices_) addClampedByIndex(idx, tailBounceAdd);
    }

    // 9. Pose & Core csmUpdateModel()
    if (_pose) {
      _pose->UpdateParameters(_model, dt);
    }
    _model->Update();
  }

  void DrawD3D11(
      ID3D11Device* device,
      ID3D11DeviceContext* context,
      uint32_t viewW,
      uint32_t viewH,
      const NativeViewConfig& viewCfg,
      float bodyPosX,
      float bodyPosY,
      float bodyPosZ) {
    if (!_model || !device || !context || viewW == 0 || viewH == 0) return;
    auto* renderer = GetRenderer<Csm::Rendering::CubismRenderer_D3D11>();
    if (!renderer) return;

    auto* deviceInfo = Csm::Rendering::CubismDeviceInfo_D3D11::GetDeviceInfo(device);
    if (deviceInfo && deviceInfo->GetOffscreenManager()) {
      deviceInfo->GetOffscreenManager()->BeginFrameProcess();
    }

    renderer->StartFrame(context);

    Csm::CubismMatrix44 projection;
    const float aspect = static_cast<float>(viewW) / static_cast<float>(viewH);
    if (_model->GetCanvasWidth() > 1.0f && viewW < viewH) {
      _modelMatrix->SetWidth(2.0f);
      projection.Scale(1.0f, aspect);
    } else {
      projection.Scale(1.0f / aspect, 1.0f);
    }

    // Apply Studio zoom, panX/panY, and subtle 6DoF body translation/lean
    const float leanScale = 1.0f + std::clamp(bodyPosZ, -1.0f, 1.0f) * 0.09f;
    const float totalZoom = std::clamp(viewCfg.zoom * leanScale, 0.25f, 4.5f);
    projection.ScaleRelative(totalZoom, totalZoom);
    projection.Translate(
        viewCfg.panX + std::clamp(bodyPosX, -1.0f, 1.0f) * 0.14f,
        viewCfg.panY + std::clamp(bodyPosY, -1.0f, 1.0f) * 0.10f);

    if (_modelMatrix) {
      projection.MultiplyByMatrix(_modelMatrix);
    }

    renderer->SetMvpMatrix(&projection);
    renderer->DrawModel();
    renderer->EndFrame();

    if (deviceInfo && deviceInfo->GetOffscreenManager()) {
      deviceInfo->GetOffscreenManager()->EndFrameProcess();
      deviceInfo->GetOffscreenManager()->ReleaseStaleRenderTextures();
    }
  }

  const std::string& GetModelName() const { return modelName_; }
  int GetTextureCount() const { return static_cast<int>(textures_.size()); }
  const std::vector<std::string>& GetParamNames() const { return paramNames_; }
  std::vector<std::string> GetExpressionNames() const {
    std::vector<std::string> out;
    out.reserve(expressions_.size());
    for (const auto& [k, _] : expressions_) out.push_back(k);
    std::sort(out.begin(), out.end());
    return out;
  }

 private:
  void LoadSingleExpression(const std::string& id, const fs::path& filePath) {
    std::vector<uint8_t> bytes;
    if (!ReadAllBytes(filePath, bytes)) return;
    Csm::ACubismMotion* motion = LoadExpression(
        bytes.data(), static_cast<Csm::csmSizeInt>(bytes.size()), id.c_str());
    if (motion) {
      auto it = expressions_.find(id);
      if (it != expressions_.end() && it->second) {
        Csm::ACubismMotion::Delete(it->second);
      }
      expressions_[id] = motion;
    }
  }

  void ReleaseMotionsAndExpressions() {
    for (auto& [_, motion] : expressions_) {
      if (motion) Csm::ACubismMotion::Delete(motion);
    }
    expressions_.clear();
  }

  Csm::ICubismModelSetting* _modelSetting = nullptr;
  fs::path modelHomeDir_;
  std::string modelName_;
  std::vector<LoadedTextureD3D11> textures_;
  std::unordered_map<std::string, Csm::ACubismMotion*> expressions_;
  std::string activeExpressionId_;
  std::vector<std::string> paramNames_;
  std::unordered_map<std::string, int> knownParams_;
  std::unordered_map<std::string, int> knownParts_;
  std::vector<int> earLeftBendIndices_;
  std::vector<int> earLeftBounceIndices_;
  std::vector<int> earRightBendIndices_;
  std::vector<int> earRightBounceIndices_;
  std::vector<int> tailBendIndices_;
  std::vector<int> tailBounceIndices_;
  float tailSideSmooth_ = 0.0f;
  bool hasPrevPose_ = false;
  float prevAngleX_ = 0.0f;
  float prevAngleY_ = 0.0f;
  float prevAngleZ_ = 0.0f;
  float prevBodyX_ = 0.0f;
  float prevBodyZ_ = 0.0f;
  float earBounceL_ = 0.0f;
  float earBounceVL_ = 0.0f;
  float earBounceR_ = 0.0f;
  float earBounceVR_ = 0.0f;
  float tailInertia_ = 0.0f;
  float tailInertiaV_ = 0.0f;
};

// ===========================================================================
// NativeCubismEngine
// ===========================================================================

NativeCubismEngine::NativeCubismEngine() = default;

NativeCubismEngine::~NativeCubismEngine() {
  Shutdown();
}

Csm::csmByte* NativeCubismEngine::LoadFileHook(const std::string filePath, Csm::csmSizeInt* outSize) {
  if (outSize) *outSize = 0;
  std::vector<fs::path> candidates;
  fs::path rel = fs::u8path(filePath);
  if (rel.is_absolute()) {
    candidates.push_back(rel);
  } else {
    if (!g_shaderBaseDir.empty()) {
      candidates.push_back(g_shaderBaseDir / rel);
      candidates.push_back(g_shaderBaseDir.parent_path().parent_path() / "third_party" / "CubismNativeFramework" / "src" / "Rendering" / "D3D11" / "Shaders" / rel.filename());
    }
    candidates.push_back(fs::current_path() / rel);
  }

  for (const auto& c : candidates) {
    std::vector<uint8_t> bytes;
    if (ReadAllBytes(c, bytes)) {
      auto* buf = static_cast<Csm::csmByte*>(std::malloc(bytes.size()));
      if (!buf) return nullptr;
      std::memcpy(buf, bytes.data(), bytes.size());
      if (outSize) *outSize = static_cast<Csm::csmSizeInt>(bytes.size());
      return buf;
    }
  }
  return nullptr;
}

void NativeCubismEngine::ReleaseBytesHook(Csm::csmByte* byteData) {
  std::free(byteData);
}

void NativeCubismEngine::CoreLogHook(const Csm::csmChar* message) {
  if (message) {
    OutputDebugStringA(message);
    OutputDebugStringA("\n");
  }
}

bool NativeCubismEngine::Initialize(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const std::wstring& exeDir,
    uint32_t initialWidth,
    uint32_t initialHeight) {
  std::lock_guard<std::mutex> lock(mutex_);
  device_ = device;
  context_ = context;
  exeDir_ = exeDir.empty() ? fs::current_path() : fs::path(exeDir);
  g_shaderBaseDir = exeDir_;
  viewWidth_ = std::max(1u, initialWidth);
  viewHeight_ = std::max(1u, initialHeight);

  CubismCoreLoader::EnsureLoaded(exeDir_.wstring());

  if (!frameworkInitialized_) {
    frameworkOption_.LogFunction = &NativeCubismEngine::CoreLogHook;
    frameworkOption_.LoggingLevel = Csm::CubismFramework::Option::LogLevel_Warning;
    frameworkOption_.LoadFileFunction = &NativeCubismEngine::LoadFileHook;
    frameworkOption_.ReleaseBytesFunction = &NativeCubismEngine::ReleaseBytesHook;

    if (!Csm::CubismFramework::StartUp(&allocator_, &frameworkOption_)) {
      lastLoadError_ = "CubismFramework::StartUp failed.";
      return false;
    }
    Csm::CubismFramework::Initialize();
    frameworkInitialized_ = true;
  }
  return true;
}

void NativeCubismEngine::Shutdown() {
  std::lock_guard<std::mutex> lock(mutex_);
  model_.reset();
  if (frameworkInitialized_) {
    Csm::Rendering::CubismDeviceInfo_D3D11::ReleaseAllDeviceInfo();
    Csm::Rendering::CubismRenderer::StaticRelease();
    Csm::CubismFramework::Dispose();
    frameworkInitialized_ = false;
  }
  device_ = nullptr;
  context_ = nullptr;
}

void NativeCubismEngine::OnResize(uint32_t width, uint32_t height) {
  std::lock_guard<std::mutex> lock(mutex_);
  viewWidth_ = std::max(1u, width);
  viewHeight_ = std::max(1u, height);
  if (model_) {
    model_->SetRenderTargetSize(viewWidth_, viewHeight_);
  }
}

bool NativeCubismEngine::AutoDiscoverAndLoadModel(const fs::path& explicitPath) {
  std::vector<fs::path> searchDirs;
  if (!explicitPath.empty()) {
    std::error_code ec;
    if (fs::is_regular_file(explicitPath, ec)) {
      return LoadModelFromFile(explicitPath);
    }
    if (fs::is_directory(explicitPath, ec)) {
      searchDirs.push_back(explicitPath);
    }
  }

  // Search standard QiTide model directories (exeDir/models, native/models, repo/models)
  searchDirs.push_back(exeDir_ / "models" / "qitide");
  searchDirs.push_back(exeDir_ / "models");
  searchDirs.push_back(exeDir_.parent_path().parent_path() / "models" / "qitide");
  searchDirs.push_back(exeDir_.parent_path().parent_path() / "models");
  searchDirs.push_back(exeDir_.parent_path().parent_path().parent_path() / "models" / "qitide");
  searchDirs.push_back(exeDir_.parent_path().parent_path().parent_path() / "public" / "characters" / "qitide");

  std::error_code ec;
  for (const auto& dir : searchDirs) {
    if (!fs::is_directory(dir, ec)) continue;
    for (const auto& entry : fs::recursive_directory_iterator(dir, ec)) {
      if (!entry.is_regular_file()) continue;
      const std::string fn = entry.path().filename().string();
      if (fn.size() > 12 && fn.compare(fn.size() - 12, 12, ".model3.json") == 0) {
        if (LoadModelFromFile(entry.path())) {
          return true;
        }
      }
    }
  }
  return false;
}

bool NativeCubismEngine::LoadModelFromFile(const fs::path& model3JsonPath, std::string* outError) {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto& coreStatus = CubismCoreLoader::EnsureLoaded(exeDir_.wstring());
  if (!coreStatus.loaded) {
    lastLoadError_ = coreStatus.message;
    if (outError) *outError = lastLoadError_;
    return false;
  }
  if (!device_ || !context_ || !frameworkInitialized_) {
    lastLoadError_ = "NativeCubismEngine D3D11 device is not initialized.";
    if (outError) *outError = lastLoadError_;
    return false;
  }

  auto nextModel = std::make_unique<QiTideCubismModel>();
  std::string err;
  if (!nextModel->LoadFromModel3Json(device_, context_, model3JsonPath, viewWidth_, viewHeight_, &err)) {
    lastLoadError_ = err;
    if (outError) *outError = err;
    return false;
  }

  model_ = std::move(nextModel);
  currentModelPath_ = fs::weakly_canonical(model3JsonPath);
  lastLoadError_.clear();
  return true;
}

void NativeCubismEngine::SetParametersPatch(const std::unordered_map<std::string, float>& patch, bool replaceAll) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (replaceAll) uiParams_.clear();
  for (const auto& [k, v] : patch) {
    if (std::isfinite(v)) uiParams_[k] = v;
  }
}

void NativeCubismEngine::SetVtsParameters(const std::unordered_map<std::string, float>& vtsParams, bool active) {
  std::lock_guard<std::mutex> lock(mutex_);
  vtsActive_ = active;
  if (active) {
    vtsParams_ = vtsParams;
  }
}

void NativeCubismEngine::SetPartVisibilityPatch(
    const std::unordered_map<std::string, std::pair<bool, float>>& partStates) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& [k, v] : partStates) {
    partStates_[k] = v;
  }
}

void NativeCubismEngine::SetExpression(const std::string& expressionId) {
  std::lock_guard<std::mutex> lock(mutex_);
  pendingExpression_ = expressionId;
  hasPendingExpression_ = true;
}

void NativeCubismEngine::TriggerEarTwitch(const std::string& side, float strength) {
  std::lock_guard<std::mutex> lock(mutex_);
  const float amp = std::clamp(std::isfinite(strength) ? strength : 1.0f, 0.25f, 1.5f);
  if (side == "L" || side == "both") {
    earTwitchTimerL_ = 0.0001f;
    earTwitchAmpL_ = amp;
  }
  if (side == "R" || side == "both") {
    earTwitchTimerR_ = 0.0001f;
    earTwitchAmpR_ = amp;
  }
}

void NativeCubismEngine::TriggerTailWag(float strength) {
  std::lock_guard<std::mutex> lock(mutex_);
  tailWagBurstAmp_ = std::clamp(std::isfinite(strength) ? strength : 1.0f, 0.3f, 1.5f);
  tailWagBurstRemaining_ = 0.95f;
  tailWagBurstPhase_ = 0.0f;
}

void NativeCubismEngine::ResetPhysics() {
  std::lock_guard<std::mutex> lock(mutex_);
  pendingPhysicsReset_ = true;
  earTwitchL_ = earTwitchVL_ = earTwitchTimerL_ = 0.0f;
  earTwitchR_ = earTwitchVR_ = earTwitchTimerR_ = 0.0f;
  tailWagBurstRemaining_ = 0.0f;
}

void NativeCubismEngine::SetViewConfig(const NativeViewConfig& cfg) {
  std::lock_guard<std::mutex> lock(mutex_);
  viewConfig_ = cfg;
}

void NativeCubismEngine::SetPhysicsConfig(const NativePhysicsConfig& cfg) {
  std::lock_guard<std::mutex> lock(mutex_);
  physicsConfig_ = cfg;
}

void NativeCubismEngine::UpdateAndRender(
    float dtRaw,
    ID3D11RenderTargetView* targetRtv,
    uint32_t viewWidth,
    uint32_t viewHeight) {
  if (!context_ || !targetRtv || viewWidth == 0 || viewHeight == 0) return;
  const float dt = std::clamp(dtRaw, 0.0005f, 0.05f);

  std::lock_guard<std::mutex> lock(mutex_);
  if (viewWidth != viewWidth_ || viewHeight != viewHeight_) {
    viewWidth_ = viewWidth;
    viewHeight_ = viewHeight;
    if (model_) model_->SetRenderTargetSize(viewWidth_, viewHeight_);
  }

  // Clear D3D11 swapchain backbuffer (premultiplied alpha!)
  const float clearColor[4] = {
      viewConfig_.transparentBg ? 0.0f : viewConfig_.bgR,
      viewConfig_.transparentBg ? 0.0f : viewConfig_.bgG,
      viewConfig_.transparentBg ? 0.0f : viewConfig_.bgB,
      viewConfig_.transparentBg ? 0.0f : 1.0f,
  };
  context_->OMSetRenderTargets(1, &targetRtv, nullptr);
  context_->ClearRenderTargetView(targetRtv, clearColor);

  D3D11_VIEWPORT vp = {};
  vp.TopLeftX = 0.0f;
  vp.TopLeftY = 0.0f;
  vp.Width = static_cast<float>(viewWidth);
  vp.Height = static_cast<float>(viewHeight);
  vp.MinDepth = 0.0f;
  vp.MaxDepth = 1.0f;
  context_->RSSetViewports(1, &vp);

  if (!model_ || viewConfig_.renderPaused) return;

  elapsedSec_ += dt;
  if (pendingPhysicsReset_) {
    pendingPhysicsReset_ = false;
    model_->ResetPhysicsState();
  }
  if (hasPendingExpression_) {
    hasPendingExpression_ = false;
    model_->SetExpressionById(pendingExpression_);
  }

  StepEarTwitchSpring(dt, earTwitchL_, earTwitchVL_, earTwitchTimerL_, earTwitchAmpL_);
  StepEarTwitchSpring(dt, earTwitchR_, earTwitchVR_, earTwitchTimerR_, earTwitchAmpR_);

  float manualWag = 0.0f;
  auto itWag = uiParams_.find("ParamTailWag");
  if (itWag != uiParams_.end() && std::isfinite(itWag->second)) {
    manualWag = std::clamp(itWag->second, 0.0f, 1.0f);
  }
  float tailSwayAdd = 0.0f;
  if (manualWag > 0.002f) {
    tailWagPhase_ += dt * (2.4f + manualWag * 2.4f);
    tailSwayAdd += (std::sin(tailWagPhase_) + 0.14f * std::sin(2.0f * tailWagPhase_ + 0.45f)) * manualWag * 0.85f;
  }
  if (tailWagBurstRemaining_ > 0.0f) {
    const float env = std::sin((tailWagBurstRemaining_ / 0.95f) * 3.14159265f);
    tailWagBurstPhase_ += dt * 7.0f;
    tailSwayAdd += std::sin(tailWagBurstPhase_) * env * tailWagBurstAmp_ * 0.95f;
    tailWagBurstRemaining_ = std::max(0.0f, tailWagBurstRemaining_ - dt);
  }

  model_->UpdateFrame(
      dt,
      uiParams_,
      vtsParams_,
      vtsActive_,
      partStates_,
      physicsConfig_,
      earTwitchL_,
      earTwitchR_,
      tailSwayAdd,
      elapsedSec_);

  auto readAxis = [&](const char* key) -> float {
    if (vtsActive_) {
      auto iv = vtsParams_.find(key);
      if (iv != vtsParams_.end() && std::isfinite(iv->second)) return iv->second;
    }
    auto iu = uiParams_.find(key);
    return (iu != uiParams_.end() && std::isfinite(iu->second)) ? iu->second : 0.0f;
  };

  // Re-bind backbuffer RTV & viewport after Cubism offscreen/clipping passes if needed
  context_->OMSetRenderTargets(1, &targetRtv, nullptr);
  context_->RSSetViewports(1, &vp);
  model_->DrawD3D11(
      device_,
      context_,
      viewWidth,
      viewHeight,
      viewConfig_,
      readAxis("ParamBodyPosX"),
      readAxis("ParamBodyPosY"),
      readAxis("ParamBodyPosZ"));
}

NativeModelInfo NativeCubismEngine::GetModelInfo() const {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto& core = CubismCoreLoader::GetStatus();
  NativeModelInfo info;
  info.coreLoaded = core.loaded;
  info.coreMessage = lastLoadError_.empty() ? core.message : lastLoadError_;
  if (model_ && model_->GetModel()) {
    info.modelLoaded = true;
    info.modelPath = PathToUtf8(currentModelPath_);
    info.modelName = model_->GetModelName();
    info.parameterCount = model_->GetModel()->GetParameterCount();
    info.partCount = model_->GetModel()->GetPartCount();
    info.drawableCount = model_->GetModel()->GetDrawableCount();
    info.textureCount = model_->GetTextureCount();
    info.expressions = model_->GetExpressionNames();
    info.parameters = model_->GetParamNames();
  }
  return info;
}

nlohmann::json NativeCubismEngine::GetStatusJson(float currentFps) const {
  const NativeModelInfo info = GetModelInfo();
  const auto& core = CubismCoreLoader::GetStatus();
  return {
      {"renderer", "Cubism SDK for Native (C++20 / Direct3D 11)"},
      {"wasm", false},
      {"coreLoaded", info.coreLoaded},
      {"coreStaticLinked", core.staticLinked},
      {"coreVersion", core.version},
      {"coreDllPath", core.dllPath},
      {"message", info.coreMessage},
      {"modelLoaded", info.modelLoaded},
      {"modelPath", info.modelPath},
      {"modelName", info.modelName},
      {"parameterCount", info.parameterCount},
      {"partCount", info.partCount},
      {"drawableCount", info.drawableCount},
      {"textureCount", info.textureCount},
      {"expressions", info.expressions},
      {"fps", std::round(currentFps)},
  };
}

}  // namespace qitide
