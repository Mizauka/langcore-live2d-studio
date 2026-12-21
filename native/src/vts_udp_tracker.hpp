#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "langrig_types.hpp"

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
  int parsedPps = 0;
  int filterHz = 0;
  int adaptiveTier = 1;  // 0 = off (1:1 full), 1 = balanced, 2 = eco
  std::vector<std::string> pcIps;
  std::string lastError;
  bool faceFound = false;
};

class OneEuroFilterCpp {
 public:
  OneEuroFilterCpp() = default;
  explicit OneEuroFilterCpp(float minCutoff, float beta = 0.06f, float dCutoff = 1.0f)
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

  void Seed(float x) {
    hasPrev_ = true;
    xPrev_ = x;
    dxPrev_ = 0.0f;
  }

  bool HasPrev() const { return hasPrev_; }
  float LastValue() const { return xPrev_; }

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
  static constexpr size_t kVtsChannelCount = 36;
  static constexpr size_t kArkBsCount = 52;

  VtsUdpTracker();
  ~VtsUdpTracker();

  bool Connect(const std::string& ip, uint16_t port = 21412, std::string* outError = nullptr);
  void Disconnect();
  void Calibrate();
  void SetConfig(const VtsTrackerConfig& cfg);
  void SetAdaptiveTier(int tier) { adaptiveTier_.store(tier < 0 ? 0 : (tier > 2 ? 2 : tier), std::memory_order_relaxed); }
  int GetAdaptiveTier() const { return adaptiveTier_.load(std::memory_order_relaxed); }

  // Lock-free hot check so disconnected RenderLoop skips mutex acquisition completely.
  bool IsConnected() const { return connectedAtomic_.load(std::memory_order_acquire); }

  VtsBridgeStatus GetStatus() const;
  nlohmann::json GetStatusJson() const;

  /**
   * Zero-allocation, zero-string-hash fast path for the native C++ render thread:
   * solves ARKit 52 only when a new adaptively-sampled UDP packet arrives, steps active
   * One-Euro filters with per-channel hysteresis deadbands, and writes directly into
   * `outParams` + `outMask`.
   */
  bool SampleParametersFast(
      float dt,
      langrig::ParamValues& outParams,
      std::array<uint8_t, langrig::kParamCount>& outMask,
      int* outHotkeyTrigger = nullptr);

  /**
   * Legacy string-map overload kept for API compatibility.
   */
  bool SampleParameters(
      float dt,
      std::unordered_map<std::string, float>& outParams,
      int* outHotkeyTrigger = nullptr,
      nlohmann::json* outTelemetryJson = nullptr);

  /** Drains the most recent raw normalized packet (built lazily on demand). */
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
    std::array<float, kArkBsCount> bs{};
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
  void ResetFiltersLocked();
  void SolvePacketTargetsLocked(const RawPacket& pkt);

  mutable std::mutex mutex_;
  std::atomic<bool> running_{false};
  std::atomic<bool> connectedAtomic_{false};
  std::atomic<int> adaptiveTier_{1};  // 0 = off (no skip), 1 = balanced, 2 = eco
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
  int parsedInWindow_ = 0;
  int parsedPps_ = 0;

  RawPacket latestPacket_;
  uint64_t latestPacketSeq_ = 0;
  uint64_t solvedPacketSeq_ = 0;
  bool hasPacket_ = false;
  bool hasUnreadRawJson_ = false;
  bool hasSolvedTargets_ = false;
  bool configDirty_ = true;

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

  std::array<OneEuroFilterCpp, kVtsChannelCount> channelFilters_{};
  std::array<float, kVtsChannelCount> targetValues_{};
  std::array<float, kVtsChannelCount> emittedValues_{};
  std::array<uint8_t, kVtsChannelCount> channelActive_{};
  std::array<uint8_t, kVtsChannelCount> settleCounter_{};
  bool hasEmittedAny_ = false;
  float filterAccumDt_ = 0.0f;
  float fastMotionHoldSec_ = 0.0f;
  uint64_t filterHzWindowStartMs_ = 0;
  int filterStepsInWindow_ = 0;
  int filterHz_ = 0;
  bool hasPrevTargetSnapshot_ = false;
  std::array<float, kVtsChannelCount> prevTargetSnapshot_{};

  std::vector<std::string> cachedPcIps_;
};

}  // namespace qitide
