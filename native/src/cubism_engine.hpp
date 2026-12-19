#pragma once

#include <d3d11.h>

#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "cubism_allocator.hpp"

namespace qitide {

struct NativeViewConfig {
  float zoom = 1.0f;
  float panX = 0.0f;
  float panY = 0.0f;
  bool transparentBg = false;
  float bgR = 0.957f;
  float bgG = 0.965f;
  float bgB = 0.984f;
  bool renderPaused = false;
};

struct NativePhysicsConfig {
  bool enabled = true;
  float hairStiffness = 1.0f;
  float hairDamping = 0.72f;
  float clothIntensity = 1.15f;
  float earBounce = 1.1f;
  float bustIntensity = 1.0f;
  bool breathEnabled = true;
  float breathSpeed = 1.0f;
  float breathAmp = 1.0f;
  bool autoBlink = true;
  float blinkInterval = 3.4f;
};

struct NativeModelInfo {
  bool coreLoaded = false;
  bool modelLoaded = false;
  std::string coreMessage;
  std::string modelPath;
  std::string modelName;
  int parameterCount = 0;
  int partCount = 0;
  int drawableCount = 0;
  int textureCount = 0;
  std::vector<std::string> expressions;
  std::vector<std::string> parameters;
};

class QiTideCubismModel;

class NativeCubismEngine {
 public:
  NativeCubismEngine();
  ~NativeCubismEngine();

  bool Initialize(
      ID3D11Device* device,
      ID3D11DeviceContext* context,
      const std::wstring& exeDir,
      uint32_t initialWidth,
      uint32_t initialHeight);
  void Shutdown();

  void OnResize(uint32_t width, uint32_t height);

  /** Attempts to auto-discover and load QiTide's `.model3.json` from `models/qitide/` or CLI path. */
  bool AutoDiscoverAndLoadModel(const std::filesystem::path& explicitPath = {});
  bool LoadModelFromFile(const std::filesystem::path& model3JsonPath, std::string* outError = nullptr);

  void SetParametersPatch(const std::unordered_map<std::string, float>& patch, bool replaceAll = false);
  void SetVtsParameters(const std::unordered_map<std::string, float>& vtsParams, bool active);
  void SetPartVisibilityPatch(const std::unordered_map<std::string, std::pair<bool, float>>& partStates);
  void SetExpression(const std::string& expressionId);
  void TriggerEarTwitch(const std::string& side, float strength = 1.0f);
  void TriggerTailWag(float strength = 1.0f);
  void ResetPhysics();
  void SetViewConfig(const NativeViewConfig& cfg);
  void SetPhysicsConfig(const NativePhysicsConfig& cfg);

  void UpdateAndRender(
      float dt,
      ID3D11RenderTargetView* targetRtv,
      uint32_t viewWidth,
      uint32_t viewHeight);

  NativeModelInfo GetModelInfo() const;
  nlohmann::json GetStatusJson(float currentFps) const;

 private:
  static Csm::csmByte* LoadFileHook(const std::string filePath, Csm::csmSizeInt* outSize);
  static void ReleaseBytesHook(Csm::csmByte* byteData);
  static void CoreLogHook(const Csm::csmChar* message);

  mutable std::mutex mutex_;
  ID3D11Device* device_ = nullptr;
  ID3D11DeviceContext* context_ = nullptr;
  std::filesystem::path exeDir_;
  uint32_t viewWidth_ = 1280;
  uint32_t viewHeight_ = 800;

  CubismAllocator allocator_;
  Csm::CubismFramework::Option frameworkOption_{};
  bool frameworkInitialized_ = false;

  std::unique_ptr<QiTideCubismModel> model_;
  std::filesystem::path currentModelPath_;
  std::string lastLoadError_;

  NativeViewConfig viewConfig_;
  NativePhysicsConfig physicsConfig_;

  std::unordered_map<std::string, float> uiParams_;
  std::unordered_map<std::string, float> vtsParams_;
  bool vtsActive_ = false;
  std::unordered_map<std::string, std::pair<bool, float>> partStates_;
  std::string pendingExpression_;
  bool hasPendingExpression_ = false;

  // Native progressive soft-limit ear-twitch & tail-wag oscillators
  float earTwitchL_ = 0.0f;
  float earTwitchVL_ = 0.0f;
  float earTwitchTimerL_ = 0.0f;
  float earTwitchAmpL_ = 0.0f;
  float earTwitchR_ = 0.0f;
  float earTwitchVR_ = 0.0f;
  float earTwitchTimerR_ = 0.0f;
  float earTwitchAmpR_ = 0.0f;

  float tailWagPhase_ = 0.0f;
  float tailWagBurstRemaining_ = 0.0f;
  float tailWagBurstPhase_ = 0.0f;
  float tailWagBurstAmp_ = 0.0f;
  float elapsedSec_ = 0.0f;
  bool pendingPhysicsReset_ = false;
};

}  // namespace qitide
