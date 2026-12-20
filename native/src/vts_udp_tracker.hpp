#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

namespace qitide {

struct VtsTrackerConfig {
  bool mirror = true;
  float smoothing = 0.42f;
  float headSensitivity = 1.0f;
  float eyeSensitivity = 1.0f;
  float mouthSensitivity = 1.0f;
};

struct VtsBridgeStatus {
  bool connected = false;
  bool receiving = false;
  std::string iphoneIp;
  uint16_t iphonePort = 21412;
  uint16_t listenPort = 0;
  int pps = 0;
  std::vector<std::string> pcIps;
  std::string lastError;
  bool faceFound = false;
};

class OneEuroFilterCpp {
 public:
  explicit OneEuroFilterCpp(float minCutoff = 1.6f, float beta = 0.06f, float dCutoff = 1.0f)
      : minCutoff_(minCutoff), beta_(beta), dCutoff_(dCutoff) {}

  void SetParams(float minCutoff, float beta) {
    minCutoff_ = minCutoff;
    beta_ = beta;
  }

  void Reset() {
    hasPrev_ = false;
    xPrev_ = 0.0f;
    dxPrev_ = 0.0f;
  }

  float Filter(float x, float dt);

 private:
  static float Alpha(float cutoff, float dt);
  bool hasPrev_ = false;
  float xPrev_ = 0.0f;
  float dxPrev_ = 0.0f;
  float minCutoff_ = 1.6f;
  float beta_ = 0.06f;
  float dCutoff_ = 1.0f;
};

/** C1-smooth symmetric soft clamp matching `src/engine/bezierWarp.ts`. */
float SoftClampCpp(float value, float limit, float kneeRatio = 0.65f);

class VtsUdpTracker {
 public:
  VtsUdpTracker();
  ~VtsUdpTracker();

  bool Connect(const std::string& ip, uint16_t port = 21412, std::string* outError = nullptr);
  void Disconnect();
  void Calibrate();
  void SetConfig(const VtsTrackerConfig& cfg);

  VtsBridgeStatus GetStatus() const;
  nlohmann::json GetStatusJson() const;

  /**
   * Samples the latest iPhone VTS ARKit 52 pose at the C++ render thread's native dt (e.g. 144/240 Hz),
   * writing solved & One-Euro-filtered Live2D parameter values into `outParams`.
   * Returns true if actively receiving live packets.
   */
  bool SampleParameters(
      float dt,
      std::unordered_map<std::string, float>& outParams,
      int* outHotkeyTrigger = nullptr,
      nlohmann::json* outTelemetryJson = nullptr);

  /** Drains the most recent raw normalized packet (if a new packet arrived since last drain) for UI EventSource parity. */
  bool ConsumeLatestRawPacketJson(nlohmann::json& outPacket);

  static std::vector<std::string> EnumerateLocalLanIps();

 private:
  struct RawVec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
  };

  struct RawPacket {
    uint64_t timestampMs = 0;
    uint64_t receivedTickMs = 0;
    int hotkey = -1;
    bool faceFound = false;
    RawVec3 rotation;
    RawVec3 position;
    RawVec3 eyeLeft;
    RawVec3 eyeRight;
    bool hasEyeLeft = false;
    bool hasEyeRight = false;
    std::unordered_map<std::string, float> blendShapes;
  };

  struct CalibrationState {
    float yaw = 0.0f;
    float pitch = 0.0f;
    float roll = 0.0f;
    float posX = 0.0f;
    float posY = 0.0f;
    float posZ = 0.0f;
    float jawOpen = 0.0f;
    float eyeLeftPitch = 0.0f;
    float eyeLeftYaw = 0.0f;
    float eyeRightPitch = 0.0f;
    float eyeRightYaw = 0.0f;
    float bsGazeLX = 0.0f;
    float bsGazeLY = 0.0f;
    float bsGazeRX = 0.0f;
    float bsGazeRY = 0.0f;
  };

  void WorkerLoop();
  void CloseSocketLocked();

  mutable std::mutex mutex_;
  std::atomic<bool> running_{false};
  std::thread worker_;

  uintptr_t socketHandle_ = ~static_cast<uintptr_t>(0);
  bool connected_ = false;
  std::string iphoneIp_;
  uint16_t iphonePort_ = 21412;
  uint16_t listenPort_ = 0;
  std::string lastError_;

  uint64_t lastPacketTickMs_ = 0;
  uint64_t ppsWindowStartMs_ = 0;
  int packetsInWindow_ = 0;
  int pps_ = 0;

  RawPacket latestPacket_;
  bool hasPacket_ = false;
  bool hasUnreadRawJson_ = false;
  nlohmann::json latestRawJson_;

  VtsTrackerConfig config_;
  CalibrationState calibration_;
  bool has3DEyeSignal_ = false;
  float lastOpenEyeLX_ = 0.0f;
  float lastOpenEyeLY_ = 0.0f;
  float lastOpenEyeRX_ = 0.0f;
  float lastOpenEyeRY_ = 0.0f;
  bool hasLastOpenEye_ = false;

  int lastHotkey_ = -1;
  uint64_t lastHotkeyTickMs_ = 0;

  std::unordered_map<std::string, OneEuroFilterCpp> filters_;
  std::vector<std::string> cachedPcIps_;
};

}  // namespace qitide
