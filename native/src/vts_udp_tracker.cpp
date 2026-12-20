#include "vts_udp_tracker.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace qitide {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr uint16_t kPreferredListenPort = 11125;

float ClampF(float v, float lo, float hi) {
  if (!std::isfinite(v)) return (lo <= 0.0f && hi >= 0.0f) ? 0.0f : lo;
  return std::max(lo, std::min(hi, v));
}

float ApplyDeadzone(float v, float dz) {
  if (std::fabs(v) <= dz) return 0.0f;
  return v > 0.0f ? (v - dz) : (v + dz);
}

float WrapAngleDeltaDeg(float deg) {
  if (!std::isfinite(deg)) return 0.0f;
  float w = std::fmod(std::fmod(deg + 180.0f, 360.0f) + 360.0f, 360.0f) - 180.0f;
  return w == 0.0f ? 0.0f : w;
}

float ReadShape(const std::unordered_map<std::string, float>& bs, const char* key) {
  auto it = bs.find(key);
  if (it == bs.end() || !std::isfinite(it->second)) return 0.0f;
  return ClampF(it->second, 0.0f, 1.0f);
}

float SuppressFloor(float value, float floorVal) {
  if (value <= floorVal) return 0.0f;
  return ClampF((value - floorVal) / std::max(1e-4f, 1.0f - floorVal), 0.0f, 1.0f);
}

uint64_t NowTickMs() {
  return static_cast<uint64_t>(GetTickCount64());
}

}  // namespace

float OneEuroFilterCpp::Alpha(float cutoff, float dt) {
  const float safeDt = std::max(0.001f, dt);
  const float tau = 1.0f / (2.0f * kPi * std::max(0.01f, cutoff));
  return 1.0f / (1.0f + tau / safeDt);
}

float OneEuroFilterCpp::Filter(float x, float dt) {
  if (!hasPrev_) {
    hasPrev_ = true;
    xPrev_ = x;
    return x;
  }
  const float safeDt = std::max(0.001f, dt);
  const float dx = (x - xPrev_) / safeDt;
  const float ad = Alpha(dCutoff_, safeDt);
  const float dxHat = ad * dx + (1.0f - ad) * dxPrev_;
  const float cutoff = minCutoff_ + beta_ * std::fabs(dxHat);
  const float a = Alpha(cutoff, safeDt);
  const float xHat = a * x + (1.0f - a) * xPrev_;
  xPrev_ = xHat;
  dxPrev_ = dxHat;
  return xHat;
}

float SoftClampCpp(float value, float limit, float kneeRatio) {
  if (!std::isfinite(value) || value == 0.0f || !std::isfinite(limit) || limit <= 0.0f) return 0.0f;
  const float r = ClampF(kneeRatio, 0.0f, 0.99f);
  const float av = std::fabs(value);
  const float knee = limit * r;
  if (av <= knee) return value;
  const float span = limit - knee;
  const float eased = knee + span * std::tanh((av - knee) / span);
  return value < 0.0f ? -eased : eased;
}

VtsUdpTracker::VtsUdpTracker() {
  WSADATA wsa = {};
  WSAStartup(MAKEWORD(2, 2), &wsa);
  cachedPcIps_ = EnumerateLocalLanIps();
  running_.store(true);
  worker_ = std::thread(&VtsUdpTracker::WorkerLoop, this);
}

VtsUdpTracker::~VtsUdpTracker() {
  running_.store(false);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    CloseSocketLocked();
  }
  if (worker_.joinable()) {
    worker_.join();
  }
  WSACleanup();
}

std::vector<std::string> VtsUdpTracker::EnumerateLocalLanIps() {
  std::vector<std::string> ips;
  ULONG bufLen = 16384;
  std::vector<uint8_t> buf(bufLen);
  auto* addrs = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());
  ULONG ret = GetAdaptersAddresses(
      AF_INET,
      GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
      nullptr,
      addrs,
      &bufLen);
  if (ret == ERROR_BUFFER_OVERFLOW) {
    buf.resize(bufLen);
    addrs = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());
    ret = GetAdaptersAddresses(
        AF_INET,
        GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
        nullptr,
        addrs,
        &bufLen);
  }
  if (ret == NO_ERROR) {
    for (auto* cur = addrs; cur != nullptr; cur = cur->Next) {
      if (cur->OperStatus != IfOperStatusUp || cur->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
      for (auto* ua = cur->FirstUnicastAddress; ua != nullptr; ua = ua->Next) {
        if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) continue;
        auto* sin = reinterpret_cast<sockaddr_in*>(ua->Address.lpSockaddr);
        char ipStr[INET_ADDRSTRLEN] = {};
        if (inet_ntop(AF_INET, &sin->sin_addr, ipStr, sizeof(ipStr))) {
          std::string s(ipStr);
          if (s != "127.0.0.1" && std::find(ips.begin(), ips.end(), s) == ips.end()) {
            ips.push_back(std::move(s));
          }
        }
      }
    }
  }
  auto rank = [](const std::string& ip) {
    if (ip.rfind("192.168.", 0) == 0) return 0;
    if (ip.rfind("10.", 0) == 0) return 1;
    if (ip.rfind("172.", 0) == 0) return 2;
    if (ip.rfind("169.254.", 0) == 0 || ip.rfind("198.18.", 0) == 0) return 9;
    return 5;
  };
  std::sort(ips.begin(), ips.end(), [&](const std::string& a, const std::string& b) {
    return rank(a) < rank(b);
  });
  return ips;
}

void VtsUdpTracker::CloseSocketLocked() {
  if (socketHandle_ != ~static_cast<uintptr_t>(0)) {
    closesocket(static_cast<SOCKET>(socketHandle_));
    socketHandle_ = ~static_cast<uintptr_t>(0);
  }
  listenPort_ = 0;
}

bool VtsUdpTracker::Connect(const std::string& ip, uint16_t port, std::string* outError) {
  std::string trimmed = ip;
  trimmed.erase(0, trimmed.find_first_not_of(" \t\r\n"));
  if (!trimmed.empty()) trimmed.erase(trimmed.find_last_not_of(" \t\r\n") + 1);

  in_addr addr = {};
  if (trimmed.empty() || inet_pton(AF_INET, trimmed.c_str(), &addr) != 1) {
    if (outError) *outError = "INVALID_IPV4_ADDRESS";
    return false;
  }
  if (port == 0) port = 21412;

  std::lock_guard<std::mutex> lock(mutex_);
  CloseSocketLocked();
  cachedPcIps_ = EnumerateLocalLanIps();

  SOCKET sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (sock == INVALID_SOCKET) {
    lastError_ = "SOCKET_CREATE_FAILED";
    if (outError) *outError = lastError_;
    return false;
  }

  // Try preferred VTS return port 11125 first, then fallback to ephemeral port 0
  sockaddr_in bindAddr = {};
  bindAddr.sin_family = AF_INET;
  bindAddr.sin_addr.s_addr = htonl(INADDR_ANY);
  bindAddr.sin_port = htons(kPreferredListenPort);
  if (bind(sock, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) == SOCKET_ERROR) {
    bindAddr.sin_port = 0;
    if (bind(sock, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) == SOCKET_ERROR) {
      closesocket(sock);
      lastError_ = "UDP_BIND_FAILED";
      if (outError) *outError = lastError_;
      return false;
    }
  }

  int addrLen = sizeof(bindAddr);
  if (getsockname(sock, reinterpret_cast<sockaddr*>(&bindAddr), &addrLen) == 0) {
    listenPort_ = ntohs(bindAddr.sin_port);
  }

  DWORD recvTimeoutMs = 120;
  setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&recvTimeoutMs), sizeof(recvTimeoutMs));

  socketHandle_ = static_cast<uintptr_t>(sock);
  iphoneIp_ = trimmed;
  iphonePort_ = port;
  connected_ = true;
  lastError_.clear();
  hasPacket_ = false;
  hasUnreadRawJson_ = false;
  lastPacketTickMs_ = 0;
  packetsInWindow_ = 0;
  pps_ = 0;
  filters_.clear();
  has3DEyeSignal_ = false;
  hasLastOpenEye_ = false;

  // Send immediate first keepalive request so VTS iOS begins streaming right away
  nlohmann::json req = {
      {"messageType", "iOSTrackingDataRequest"},
      {"time", 4.5},
      {"sentBy", "QiTideNativeStudio"},
      {"ports", nlohmann::json::array({listenPort_})},
  };
  const std::string payload = req.dump();
  sockaddr_in dest = {};
  dest.sin_family = AF_INET;
  dest.sin_port = htons(iphonePort_);
  dest.sin_addr = addr;
  sendto(sock, payload.data(), static_cast<int>(payload.size()), 0, reinterpret_cast<sockaddr*>(&dest), sizeof(dest));
  return true;
}

void VtsUdpTracker::Disconnect() {
  std::lock_guard<std::mutex> lock(mutex_);
  connected_ = false;
  hasPacket_ = false;
  hasUnreadRawJson_ = false;
  lastPacketTickMs_ = 0;
  packetsInWindow_ = 0;
  pps_ = 0;
  lastError_.clear();
  filters_.clear();
  CloseSocketLocked();
}

void VtsUdpTracker::Calibrate() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!hasPacket_) {
    calibration_ = {};
    filters_.clear();
    return;
  }
  calibration_.yaw = latestPacket_.rotation.x;
  calibration_.pitch = latestPacket_.rotation.y;
  calibration_.roll = latestPacket_.rotation.z;
  calibration_.posX = latestPacket_.position.x;
  calibration_.posY = latestPacket_.position.y;
  calibration_.posZ = latestPacket_.position.z;
  calibration_.jawOpen = ReadShape(latestPacket_.blendShapes, "jawOpen");
  calibration_.eyeLeftPitch = latestPacket_.eyeLeft.x;
  calibration_.eyeLeftYaw = latestPacket_.eyeLeft.y;
  calibration_.eyeRightPitch = latestPacket_.eyeRight.x;
  calibration_.eyeRightYaw = latestPacket_.eyeRight.y;
  calibration_.bsGazeLX =
      (ReadShape(latestPacket_.blendShapes, "eyeLookOutLeft") - ReadShape(latestPacket_.blendShapes, "eyeLookInLeft")) * 1.8f;
  calibration_.bsGazeLY =
      (ReadShape(latestPacket_.blendShapes, "eyeLookUpLeft") - ReadShape(latestPacket_.blendShapes, "eyeLookDownLeft")) * 1.25f;
  calibration_.bsGazeRX =
      (ReadShape(latestPacket_.blendShapes, "eyeLookInRight") - ReadShape(latestPacket_.blendShapes, "eyeLookOutRight")) * 1.8f;
  calibration_.bsGazeRY =
      (ReadShape(latestPacket_.blendShapes, "eyeLookUpRight") - ReadShape(latestPacket_.blendShapes, "eyeLookDownRight")) * 1.25f;
  lastOpenEyeLX_ = lastOpenEyeLY_ = lastOpenEyeRX_ = lastOpenEyeRY_ = 0.0f;
  hasLastOpenEye_ = true;
  filters_.clear();
}

void VtsUdpTracker::SetConfig(const VtsTrackerConfig& cfg) {
  std::lock_guard<std::mutex> lock(mutex_);
  config_ = cfg;
}

VtsBridgeStatus VtsUdpTracker::GetStatus() const {
  std::lock_guard<std::mutex> lock(mutex_);
  const uint64_t now = NowTickMs();
  const bool receiving = connected_ && lastPacketTickMs_ > 0 && (now - lastPacketTickMs_ < 1800);
  VtsBridgeStatus st;
  st.connected = connected_;
  st.receiving = receiving;
  st.iphoneIp = iphoneIp_;
  st.iphonePort = iphonePort_;
  st.listenPort = listenPort_;
  st.pps = receiving ? pps_ : 0;
  st.pcIps = cachedPcIps_;
  st.lastError = lastError_;
  st.faceFound = receiving && hasPacket_ && latestPacket_.faceFound;
  return st;
}

nlohmann::json VtsUdpTracker::GetStatusJson() const {
  const VtsBridgeStatus st = GetStatus();
  return {
      {"connected", st.connected},
      {"receiving", st.receiving},
      {"iphoneIp", st.iphoneIp},
      {"iphonePort", st.iphonePort},
      {"listenPort", st.listenPort},
      {"pps", st.pps},
      {"pcIps", st.pcIps},
      {"lastError", st.lastError.empty() ? nlohmann::json(nullptr) : nlohmann::json(st.lastError)},
      {"faceFound", st.faceFound},
  };
}

bool VtsUdpTracker::ConsumeLatestRawPacketJson(nlohmann::json& outPacket) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!hasUnreadRawJson_) return false;
  outPacket = latestRawJson_;
  hasUnreadRawJson_ = false;
  return true;
}

void VtsUdpTracker::WorkerLoop() {
  uint64_t lastKeepaliveMs = 0;
  char buf[32768];

  while (running_.load()) {
    SOCKET sock = INVALID_SOCKET;
    std::string targetIp;
    uint16_t targetPort = 21412;
    uint16_t localPort = 0;
    bool isConnected = false;

    {
      std::lock_guard<std::mutex> lock(mutex_);
      isConnected = connected_ && socketHandle_ != ~static_cast<uintptr_t>(0);
      if (isConnected) {
        sock = static_cast<SOCKET>(socketHandle_);
        targetIp = iphoneIp_;
        targetPort = iphonePort_;
        localPort = listenPort_;
      }
    }

    if (!isConnected || sock == INVALID_SOCKET) {
      Sleep(50);
      continue;
    }

    const uint64_t now = NowTickMs();
    if (now - lastKeepaliveMs >= 950 && !targetIp.empty() && localPort > 0) {
      lastKeepaliveMs = now;
      nlohmann::json req = {
          {"messageType", "iOSTrackingDataRequest"},
          {"time", 4.5},
          {"sentBy", "QiTideNativeStudio"},
          {"ports", nlohmann::json::array({localPort})},
      };
      const std::string payload = req.dump();
      sockaddr_in dest = {};
      dest.sin_family = AF_INET;
      dest.sin_port = htons(targetPort);
      if (inet_pton(AF_INET, targetIp.c_str(), &dest.sin_addr) == 1) {
        sendto(sock, payload.data(), static_cast<int>(payload.size()), 0, reinterpret_cast<sockaddr*>(&dest), sizeof(dest));
      }
    }

    sockaddr_in sender = {};
    int senderLen = sizeof(sender);
    const int n = recvfrom(sock, buf, sizeof(buf) - 1, 0, reinterpret_cast<sockaddr*>(&sender), &senderLen);
    if (n <= 0) {
      std::lock_guard<std::mutex> lock(mutex_);
      const uint64_t tick = NowTickMs();
      if (tick - ppsWindowStartMs_ >= 1000) {
        pps_ = packetsInWindow_;
        packetsInWindow_ = 0;
        ppsWindowStartMs_ = tick;
      }
      continue;
    }

    buf[n] = '\0';
    nlohmann::json j = nlohmann::json::parse(buf, buf + n, nullptr, false);
    if (j.is_discarded() || !j.is_object()) continue;

    auto getObj = [&](const char* a, const char* b) -> nlohmann::json {
      if (j.contains(a) && j[a].is_object()) return j[a];
      if (j.contains(b) && j[b].is_object()) return j[b];
      return nlohmann::json::object();
    };
    auto readFloat = [](const nlohmann::json& o, const char* k, float def = 0.0f) -> float {
      if (o.contains(k) && o[k].is_number()) return o[k].get<float>();
      return def;
    };

    RawPacket pkt;
    pkt.receivedTickMs = NowTickMs();
    pkt.timestampMs = j.value("Timestamp", j.value("timestamp", pkt.receivedTickMs));
    pkt.hotkey = j.value("Hotkey", j.value("hotkey", -1));
    pkt.faceFound = j.value("FaceFound", j.value("faceFound", false));

    const auto rot = getObj("Rotation", "rotation");
    pkt.rotation = {readFloat(rot, "x"), readFloat(rot, "y"), readFloat(rot, "z")};
    const auto pos = getObj("Position", "position");
    pkt.position = {readFloat(pos, "x"), readFloat(pos, "y"), readFloat(pos, "z")};

    const auto eyeL = getObj("EyeLeft", "eyeLeft");
    pkt.eyeLeft = {readFloat(eyeL, "x"), readFloat(eyeL, "y"), readFloat(eyeL, "z")};
    pkt.hasEyeLeft = std::fabs(pkt.eyeLeft.x) > 1e-4f || std::fabs(pkt.eyeLeft.y) > 1e-4f;

    const auto eyeR = getObj("EyeRight", "eyeRight");
    pkt.eyeRight = {readFloat(eyeR, "x"), readFloat(eyeR, "y"), readFloat(eyeR, "z")};
    pkt.hasEyeRight = std::fabs(pkt.eyeRight.x) > 1e-4f || std::fabs(pkt.eyeRight.y) > 1e-4f;

    nlohmann::json bsOut = nlohmann::json::object();
    const nlohmann::json* rawBs = j.contains("BlendShapes") ? &j["BlendShapes"]
                                : j.contains("blendShapes") ? &j["blendShapes"]
                                                            : nullptr;
    if (rawBs && rawBs->is_array()) {
      for (const auto& item : *rawBs) {
        if (!item.is_object() || !item.contains("k") || !item["k"].is_string()) continue;
        std::string key = item["k"].get<std::string>();
        if (key.empty()) continue;
        key[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(key[0])));
        const float val = (item.contains("v") && item["v"].is_number()) ? item["v"].get<float>() : 0.0f;
        pkt.blendShapes[key] = val;
        bsOut[key] = val;
      }
    } else if (rawBs && rawBs->is_object()) {
      for (auto it = rawBs->begin(); it != rawBs->end(); ++it) {
        std::string key = it.key();
        if (key.empty() || !it.value().is_number()) continue;
        key[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(key[0])));
        const float val = it.value().get<float>();
        pkt.blendShapes[key] = val;
        bsOut[key] = val;
      }
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (!connected_) continue;
    lastPacketTickMs_ = pkt.receivedTickMs;
    packetsInWindow_++;
    if (pkt.receivedTickMs - ppsWindowStartMs_ >= 1000) {
      pps_ = packetsInWindow_;
      packetsInWindow_ = 0;
      ppsWindowStartMs_ = pkt.receivedTickMs;
    }
    if (pkt.hasEyeLeft || pkt.hasEyeRight) {
      has3DEyeSignal_ = true;
    }
    latestPacket_ = std::move(pkt);
    hasPacket_ = true;

    latestRawJson_ = {
        {"timestamp", latestPacket_.timestampMs},
        {"hotkey", latestPacket_.hotkey},
        {"faceFound", latestPacket_.faceFound},
        {"rotation", {{"x", latestPacket_.rotation.x}, {"y", latestPacket_.rotation.y}, {"z", latestPacket_.rotation.z}}},
        {"position", {{"x", latestPacket_.position.x}, {"y", latestPacket_.position.y}, {"z", latestPacket_.position.z}}},
        {"eyeLeft", {{"x", latestPacket_.eyeLeft.x}, {"y", latestPacket_.eyeLeft.y}, {"z", latestPacket_.eyeLeft.z}}},
        {"eyeRight", {{"x", latestPacket_.eyeRight.x}, {"y", latestPacket_.eyeRight.y}, {"z", latestPacket_.eyeRight.z}}},
        {"blendShapes", std::move(bsOut)},
        {"pps", pps_},
    };
    hasUnreadRawJson_ = true;
  }
}

bool VtsUdpTracker::SampleParameters(
    float dt,
    std::unordered_map<std::string, float>& outParams,
    int* outHotkeyTrigger,
    nlohmann::json* outTelemetryJson) {
  if (outHotkeyTrigger) *outHotkeyTrigger = -1;

  std::lock_guard<std::mutex> lock(mutex_);
  const uint64_t now = NowTickMs();
  const bool receiving = connected_ && hasPacket_ && (now - lastPacketTickMs_ < 1800);
  if (!receiving) return false;

  const RawPacket& pkt = latestPacket_;
  if (pkt.hotkey >= 1 && pkt.hotkey <= 8) {
    if (pkt.hotkey != lastHotkey_ || (now - lastHotkeyTickMs_ > 450)) {
      lastHotkey_ = pkt.hotkey;
      lastHotkeyTickMs_ = now;
      if (outHotkeyTrigger) *outHotkeyTrigger = pkt.hotkey;
    }
  } else if (pkt.hotkey == -1) {
    lastHotkey_ = -1;
  }

  if (!pkt.faceFound) {
    if (outTelemetryJson) {
      *outTelemetryJson = {
          {"active", true},
          {"fps", pps_},
          {"faceDetected", false},
          {"confidence", 0.0f},
          {"headYaw", 0.0f},
          {"headPitch", 0.0f},
          {"headRoll", 0.0f},
          {"jawOpen", 0.0f},
          {"eyeBlinkL", 0.0f},
          {"eyeBlinkR", 0.0f},
      };
    }
    return true;
  }

  const bool mirror = config_.mirror;
  const float mirrorSign = mirror ? -1.0f : 1.0f;
  const float screenRightSign = mirror ? 1.0f : -1.0f;
  const float headSens = ClampF(config_.headSensitivity, 0.25f, 2.5f);
  const float eyeSens = ClampF(config_.eyeSensitivity, 0.25f, 2.5f);
  const float mouthSens = ClampF(config_.mouthSensitivity, 0.25f, 2.5f);
  const auto& bs = pkt.blendShapes;

  // 1. Soft-clamped Head Angles (+X screen-right, +Y up, +Z clockwise)
  const float yawDeg = SoftClampCpp(
      WrapAngleDeltaDeg(pkt.rotation.x - calibration_.yaw) * 1.05f * headSens * screenRightSign, 30.0f, 0.65f);
  const float pitchDeg = SoftClampCpp(
      -WrapAngleDeltaDeg(pkt.rotation.y - calibration_.pitch) * 1.05f * headSens, 30.0f, 0.65f);
  const float rollDeg = SoftClampCpp(
      WrapAngleDeltaDeg(pkt.rotation.z - calibration_.roll) * 1.0f * headSens * mirrorSign, 30.0f, 0.65f);

  // 2. 6DoF Body Position & Soft-clamped Body Angles (matches iphoneTracker.ts)
  const float sensGain = 0.55f + 0.45f * headSens;
  const float dxPos = ApplyDeadzone((pkt.position.x - calibration_.posX) * mirrorSign, 0.25f);
  const float dyPos = ApplyDeadzone(pkt.position.y - calibration_.posY, 0.25f);
  const float dzPos = ApplyDeadzone(-(pkt.position.z - calibration_.posZ), 0.25f);
  const float bodyPosX = ClampF(std::tanh((dxPos / 6.0f) * sensGain), -1.0f, 1.0f);
  const float bodyPosY = ClampF(std::tanh((dyPos / 5.0f) * sensGain), -1.0f, 1.0f);
  const float bodyPosZ = ClampF(std::tanh((dzPos / 5.0f) * sensGain), -1.0f, 1.0f);
  const float posLeanX = SoftClampCpp((pkt.position.x - calibration_.posX) * 0.9f * mirrorSign, 8.0f, 0.65f);

  const float bodyAngleX = SoftClampCpp(yawDeg * 0.38f + posLeanX * 0.5f, 15.0f, 0.65f);
  const float bodyAngleY = SoftClampCpp(pitchDeg * 0.24f, 10.0f, 0.65f);
  const float bodyAngleZ = SoftClampCpp(rollDeg * 0.44f + posLeanX * 0.35f, 12.0f, 0.65f);

  // 3. Eyes Open + Wide + Blink-gated 3D Gaze + Differential Vergence (matches iphoneTracker.ts)
  const float vtsBlinkL = ReadShape(bs, "eyeBlinkLeft");
  const float vtsBlinkR = ReadShape(bs, "eyeBlinkRight");
  const float wideL = std::max(0.0f, ReadShape(bs, "eyeWideLeft") - 0.04f);
  const float wideR = std::max(0.0f, ReadShape(bs, "eyeWideRight") - 0.04f);
  const float rawEyeOpenL = ClampF(1.0f - vtsBlinkL * 1.28f * eyeSens + wideL * 0.56f * eyeSens, 0.0f, 1.25f);
  const float rawEyeOpenR = ClampF(1.0f - vtsBlinkR * 1.28f * eyeSens + wideR * 0.56f * eyeSens, 0.0f, 1.25f);
  const float eyeLOpen = mirror ? rawEyeOpenL : rawEyeOpenR;
  const float eyeROpen = mirror ? rawEyeOpenR : rawEyeOpenL;

  float rawLX = 0.0f, rawLY = 0.0f, rawRX = 0.0f, rawRY = 0.0f;
  if (has3DEyeSignal_) {
    rawLX = (WrapAngleDeltaDeg(pkt.eyeLeft.y - calibration_.eyeLeftYaw) / 22.0f) * eyeSens;
    rawLY = (-WrapAngleDeltaDeg(pkt.eyeLeft.x - calibration_.eyeLeftPitch) / 18.0f) * eyeSens;
    rawRX = (WrapAngleDeltaDeg(pkt.eyeRight.y - calibration_.eyeRightYaw) / 22.0f) * eyeSens;
    rawRY = (-WrapAngleDeltaDeg(pkt.eyeRight.x - calibration_.eyeRightPitch) / 18.0f) * eyeSens;
  } else {
    const float bsLX = (ReadShape(bs, "eyeLookOutLeft") - ReadShape(bs, "eyeLookInLeft")) * 1.8f;
    const float bsLY = (ReadShape(bs, "eyeLookUpLeft") - ReadShape(bs, "eyeLookDownLeft")) * 1.25f;
    const float bsRX = (ReadShape(bs, "eyeLookInRight") - ReadShape(bs, "eyeLookOutRight")) * 1.8f;
    const float bsRY = (ReadShape(bs, "eyeLookUpRight") - ReadShape(bs, "eyeLookDownRight")) * 1.25f;
    rawLX = (bsLX - calibration_.bsGazeLX) * eyeSens;
    rawLY = (bsLY - calibration_.bsGazeLY) * eyeSens;
    rawRX = (bsRX - calibration_.bsGazeRX) * eyeSens;
    rawRY = (bsRY - calibration_.bsGazeRY) * eyeSens;
  }
  rawLX = ClampF(rawLX, -1.0f, 1.0f);
  rawLY = ClampF(rawLY, -1.0f, 1.0f);
  rawRX = ClampF(rawRX, -1.0f, 1.0f);
  rawRY = ClampF(rawRY, -1.0f, 1.0f);

  const float freezeL = ClampF((vtsBlinkL - 0.30f) / (0.55f - 0.30f), 0.0f, 1.0f);
  const float freezeR = ClampF((vtsBlinkR - 0.30f) / (0.55f - 0.30f), 0.0f, 1.0f);
  float gatedLX = rawLX, gatedLY = rawLY, gatedRX = rawRX, gatedRY = rawRY;
  if (freezeL > 0.0f && freezeR > 0.0f && hasLastOpenEye_) {
    gatedLX = rawLX + (lastOpenEyeLX_ - rawLX) * freezeL;
    gatedLY = rawLY + (lastOpenEyeLY_ - rawLY) * freezeL;
    gatedRX = rawRX + (lastOpenEyeRX_ - rawRX) * freezeR;
    gatedRY = rawRY + (lastOpenEyeRY_ - rawRY) * freezeR;
  } else if (freezeL > 0.0f) {
    gatedLX = rawLX + (rawRX - rawLX) * freezeL;
    gatedLY = rawLY + (rawRY - rawLY) * freezeL;
  } else if (freezeR > 0.0f) {
    gatedRX = rawRX + (rawLX - rawRX) * freezeR;
    gatedRY = rawRY + (rawLY - rawRY) * freezeR;
  }
  if (freezeL == 0.0f) {
    lastOpenEyeLX_ = rawLX;
    lastOpenEyeLY_ = rawLY;
    hasLastOpenEye_ = true;
  } else if (freezeL >= 1.0f && freezeR == 0.0f) {
    lastOpenEyeLX_ = rawRX;
    lastOpenEyeLY_ = rawRY;
    hasLastOpenEye_ = true;
  }
  if (freezeR == 0.0f) {
    lastOpenEyeRX_ = rawRX;
    lastOpenEyeRY_ = rawRY;
    hasLastOpenEye_ = true;
  } else if (freezeR >= 1.0f && freezeL == 0.0f) {
    lastOpenEyeRX_ = rawLX;
    lastOpenEyeRY_ = rawLY;
    hasLastOpenEye_ = true;
  }

  const float avatarLX = (mirror ? gatedLX : gatedRX) * screenRightSign;
  const float avatarLY = mirror ? gatedLY : gatedRY;
  const float avatarRX = (mirror ? gatedRX : gatedLX) * screenRightSign;
  const float avatarRY = mirror ? gatedRY : gatedLY;
  const float gazeX = ClampF((avatarLX + avatarRX) * 0.5f, -1.0f, 1.0f);
  const float gazeY = ClampF((avatarLY + avatarRY) * 0.5f, -1.0f, 1.0f);
  const float gazeDiffX = ClampF((avatarLX - avatarRX) * 0.5f, -0.5f, 0.2f);
  const float gazeDiffY = ClampF((avatarLY - avatarRY) * 0.5f, -0.25f, 0.25f);

  // 4. Brows
  const float browUpInner = ReadShape(bs, "browInnerUp");
  const float browUpL = ReadShape(bs, "browOuterUpLeft");
  const float browUpR = ReadShape(bs, "browOuterUpRight");
  const float browDownL = ReadShape(bs, "browDownLeft");
  const float browDownR = ReadShape(bs, "browDownRight");
  const float rawBrowLY = SoftClampCpp((browUpL * 0.72f + browUpInner * 0.62f - browDownL * 1.05f) * 1.28f, 1.0f, 0.72f);
  const float rawBrowRY = SoftClampCpp((browUpR * 0.72f + browUpInner * 0.62f - browDownR * 1.05f) * 1.28f, 1.0f, 0.72f);
  const float rawBrowLAngle = SoftClampCpp((browUpInner * 0.95f - browDownL) * 0.85f, 1.0f, 0.72f);
  const float rawBrowRAngle = SoftClampCpp((browUpInner * 0.95f - browDownR) * 0.85f, 1.0f, 0.72f);
  const float rawBrowLForm = SoftClampCpp((browUpL + browUpInner * 0.58f - browDownL) * 0.85f, 1.0f, 0.72f);
  const float rawBrowRForm = SoftClampCpp((browUpR + browUpInner * 0.58f - browDownR) * 0.85f, 1.0f, 0.72f);

  // 5. Mouth, Jaw, Shock/Funnel decoupling, TongueOut, Cheek & Eye-Smile (exact arkitMouthCheek.ts IPHONE_PROFILE)
  const float rawJaw = ReadShape(bs, "jawOpen");
  const float mouthClose = ReadShape(bs, "mouthClose");
  const float effectiveJaw = std::max(0.0f, rawJaw - calibration_.jawOpen * 0.6f - mouthClose * 0.45f);
  float mouthOpenY = effectiveJaw <= 0.055f ? 0.0f : ClampF((effectiveJaw - 0.055f) * 1.65f * mouthSens, 0.0f, 1.0f);

  const float smileL = ReadShape(bs, "mouthSmileLeft");
  const float smileR = ReadShape(bs, "mouthSmileRight");
  const float smileAvg = (smileL + smileR) * 0.5f;
  const float frownAvg = (ReadShape(bs, "mouthFrownLeft") + ReadShape(bs, "mouthFrownRight")) * 0.5f;
  const float pucker = ClampF(ReadShape(bs, "mouthPucker") * 1.35f * mouthSens, 0.0f, 1.0f);
  const float rawFunnel = ClampF(ReadShape(bs, "mouthFunnel") * 1.4f * mouthSens, 0.0f, 1.0f);

  const float eyeWideAvg = (ReadShape(bs, "eyeWideLeft") + ReadShape(bs, "eyeWideRight")) * 0.5f;
  const float browUpAvg = (browUpInner + 0.5f * (browUpL + browUpR)) * 0.5f;
  const float shockEye = SuppressFloor(eyeWideAvg, 0.12f);
  const float shockBrow = SuppressFloor(browUpAvg, 0.22f);
  const float shockJaw = SuppressFloor(rawJaw, 0.14f);
  const float deliberateGrin = ClampF((smileAvg - 0.30f) / 0.24f, 0.0f, 1.0f);
  const float shockFace = ClampF(shockEye * 1.35f + shockBrow * 0.65f, 0.0f, 1.0f);
  const float shockMouth = ClampF(shockFace * shockJaw * 2.4f, 0.0f, 1.0f) * (1.0f - deliberateGrin);
  const float funnel = ClampF(rawFunnel + shockMouth * 0.42f, 0.0f, 1.0f);

  const float stretchAvg = (SuppressFloor(ReadShape(bs, "mouthStretchLeft"), 0.03f) +
                            SuppressFloor(ReadShape(bs, "mouthStretchRight"), 0.03f)) * 0.5f;
  const float dimpleAvg = (SuppressFloor(ReadShape(bs, "mouthDimpleLeft"), 0.04f) +
                           SuppressFloor(ReadShape(bs, "mouthDimpleRight"), 0.04f)) * 0.5f;
  const float formPositiveGate =
      1.0f - ClampF(frownAvg * 1.4f + pucker * 0.6f + rawFunnel * 0.65f + shockMouth * 1.1f, 0.0f, 1.0f);
  const float shockOrFunnelMask = ClampF(shockMouth + rawFunnel * 0.65f, 0.0f, 1.0f) * (1.0f - deliberateGrin);
  const float effectiveBias = 0.12f * (1.0f - shockOrFunnelMask);
  const float effectiveSmileAvg = smileAvg * (1.0f - shockMouth * 0.80f);
  const float mouthForm = ClampF(
      effectiveBias + effectiveSmileAvg * 1.25f +
          (stretchAvg * 0.38f + dimpleAvg * 0.24f) * formPositiveGate -
          frownAvg * 1.05f - pucker * 0.5f -
          (rawFunnel * 0.38f + shockMouth * 0.52f) * (1.0f - deliberateGrin),
      -1.0f, 1.0f);

  // VTS iOS swapped L/R naming
  const float mouthDelta = ReadShape(bs, "mouthLeft") - ReadShape(bs, "mouthRight");
  const float jawDelta = SuppressFloor(ReadShape(bs, "jawLeft"), 0.02f) - SuppressFloor(ReadShape(bs, "jawRight"), 0.02f);
  const float baseMouthX = ClampF((mouthDelta * 1.1f + jawDelta * 0.55f) * screenRightSign, -1.0f, 1.0f);

  // VBridger fine mouth & nose sneer (matches vbridgerMouth.ts iphone profile)
  const float pressAvg = (ReadShape(bs, "mouthPressLeft") + ReadShape(bs, "mouthPressRight")) * 0.5f;
  const float rollAvg = (ReadShape(bs, "mouthRollUpper") + ReadShape(bs, "mouthRollLower")) * 0.5f;
  const float rawPress = std::min(1.0f, std::max(pressAvg, rollAvg) + std::min(pressAvg, rollAvg) * 0.35f);
  const float shrugLower = ReadShape(bs, "mouthShrugLower");
  const float shrugSec = std::max(ReadShape(bs, "mouthShrugUpper") * 0.85f, ReadShape(bs, "jawForward") * 0.75f);
  const float rawShrug = std::min(1.0f, std::max(shrugLower, shrugSec) + std::min(shrugLower, shrugSec) * 0.3f);
  const float upperUpL = ReadShape(bs, "mouthUpperUpLeft");
  const float upperUpR = ReadShape(bs, "mouthUpperUpRight");
  const float sneerL = ReadShape(bs, "noseSneerLeft");
  const float sneerR = ReadShape(bs, "noseSneerRight");
  const float mouthPress = ClampF(SuppressFloor(rawPress, 0.04f) * 1.25f * mouthSens, 0.0f, 1.0f);
  const float mouthShrug = ClampF(SuppressFloor(rawShrug, 0.05f) * 1.22f * mouthSens, 0.0f, 1.0f);
  const float mouthUpperUp = ClampF(SuppressFloor((upperUpL + upperUpR) * 0.5f, 0.04f) * 1.35f * mouthSens, 0.0f, 1.0f);
  const float mouthLowerDown = ClampF(
      SuppressFloor((ReadShape(bs, "mouthLowerDownLeft") + ReadShape(bs, "mouthLowerDownRight")) * 0.5f, 0.04f) * 1.3f * mouthSens,
      0.0f, 1.0f);
  const float noseSneer = ClampF(SuppressFloor((sneerL + sneerR) * 0.5f, 0.05f) * 1.35f * mouthSens, 0.0f, 1.0f);
  const float rawAsym = (upperUpL - upperUpR) * 0.65f + (sneerL - sneerR) * 0.35f;
  const float asymMag = ClampF(SuppressFloor(std::fabs(rawAsym), 0.06f) * 0.32f * mouthSens, 0.0f, 1.0f);
  const float asymMouthX = asymMag == 0.0f ? 0.0f : (rawAsym >= 0.0f ? 1.0f : -1.0f) * std::min(0.28f, asymMag) * screenRightSign;
  const float mouthX = SoftClampCpp(baseMouthX + asymMouthX, 1.0f, 0.72f);

  const float rawTongue = ReadShape(bs, "tongueOut");
  const float tongueOut = rawTongue <= 0.08f ? 0.0f : ClampF(((rawTongue - 0.08f) / 0.92f) * 1.25f * mouthSens, 0.0f, 1.0f);
  if (tongueOut > 0.001f) {
    const float tt = ClampF((tongueOut - 0.02f) / 0.18f, 0.0f, 1.0f);
    const float tongueFloor = tt * tt * (3.0f - 2.0f * tt) * 0.30f;
    mouthOpenY = std::max(mouthOpenY, tongueFloor);
  }

  const float cheekSquintL = ReadShape(bs, "cheekSquintLeft");
  const float cheekSquintR = ReadShape(bs, "cheekSquintRight");
  const float cheekSquintAvg = (cheekSquintL + cheekSquintR) * 0.5f;
  const float cheekPuff = ClampF(ReadShape(bs, "cheekPuff") * 1.4f, 0.0f, 1.0f);
  const float cheek = ClampF(0.2f + effectiveSmileAvg * 0.45f + cheekPuff * 0.35f + cheekSquintAvg * 0.28f, 0.0f, 0.85f);

  const float eyeSquintL = ReadShape(bs, "eyeSquintLeft");
  const float eyeSquintR = ReadShape(bs, "eyeSquintRight");
  const float eyeWideL = SuppressFloor(ReadShape(bs, "eyeWideLeft"), 0.12f);
  const float eyeWideR = SuppressFloor(ReadShape(bs, "eyeWideRight"), 0.12f);
  const float wideSuppressL = 1.0f - ClampF(eyeWideL * 2.0f, 0.0f, 1.0f) * (1.0f - deliberateGrin);
  const float wideSuppressR = 1.0f - ClampF(eyeWideR * 2.0f, 0.0f, 1.0f) * (1.0f - deliberateGrin);
  const float rawEyeSmileL = ClampF((smileL * 0.45f + eyeSquintL * 0.40f + cheekSquintL * 0.22f) * 0.85f, 0.0f, 0.65f) * wideSuppressL;
  const float rawEyeSmileR = ClampF((smileR * 0.45f + eyeSquintR * 0.40f + cheekSquintR * 0.22f) * 0.85f, 0.0f, 0.65f) * wideSuppressR;

  const std::pair<const char*, float> targets[] = {
      {"ParamAngleX", yawDeg},
      {"ParamAngleY", pitchDeg},
      {"ParamAngleZ", rollDeg},
      {"ParamBodyAngleX", bodyAngleX},
      {"ParamBodyAngleY", bodyAngleY},
      {"ParamBodyAngleZ", bodyAngleZ},
      {"ParamBodyPosX", bodyPosX},
      {"ParamBodyPosY", bodyPosY},
      {"ParamBodyPosZ", bodyPosZ},
      {"ParamEyeLOpen", eyeLOpen},
      {"ParamEyeROpen", eyeROpen},
      {"ParamEyeLSmile", mirror ? rawEyeSmileL : rawEyeSmileR},
      {"ParamEyeRSmile", mirror ? rawEyeSmileR : rawEyeSmileL},
      {"ParamEyeBallX", gazeX},
      {"ParamEyeBallY", gazeY},
      {"ParamEyeBallDiffX", gazeDiffX},
      {"ParamEyeBallDiffY", gazeDiffY},
      {"ParamBrowLY", mirror ? rawBrowLY : rawBrowRY},
      {"ParamBrowRY", mirror ? rawBrowRY : rawBrowLY},
      {"ParamBrowLAngle", mirror ? rawBrowLAngle : rawBrowRAngle},
      {"ParamBrowRAngle", mirror ? rawBrowRAngle : rawBrowLAngle},
      {"ParamBrowLForm", mirror ? rawBrowLForm : rawBrowRForm},
      {"ParamBrowRForm", mirror ? rawBrowRForm : rawBrowLForm},
      {"ParamMouthOpenY", mouthOpenY},
      {"ParamMouthForm", mouthForm},
      {"ParamMouthFunnel", funnel},
      {"ParamMouthPucker", pucker},
      {"ParamMouthX", mouthX},
      {"ParamMouthTongueOut", tongueOut},
      {"ParamMouthPress", mouthPress},
      {"ParamMouthShrug", mouthShrug},
      {"ParamMouthUpperUp", mouthUpperUp},
      {"ParamMouthLowerDown", mouthLowerDown},
      {"ParamNoseSneer", noseSneer},
      {"ParamCheekPuff", cheekPuff},
      {"ParamCheek", cheek},
  };

  const float smooth = ClampF(config_.smoothing, 0.0f, 0.95f);
  const float baseMinCutoff = 0.85f + (1.0f - smooth) * 4.2f;
  const float baseBeta = 0.03f + (1.0f - smooth) * 0.16f;

  for (const auto& [key, val] : targets) {
    std::string k(key);
    const bool isEyeDiff = k == "ParamEyeBallDiffX" || k == "ParamEyeBallDiffY";
    const bool isEye = !isEyeDiff && k.find("Eye") != std::string::npos;
    const bool isMouth = k.find("Mouth") != std::string::npos;
    const bool isPos = k.rfind("ParamBodyPos", 0) == 0;
    const float minC = isEye ? baseMinCutoff * 1.75f : (isMouth || isPos) ? baseMinCutoff * 0.78f : baseMinCutoff;
    const float beta = isEye ? baseBeta * 1.9f : isMouth ? baseBeta * 0.75f : isPos ? baseBeta * 0.72f : baseBeta;

    auto& f = filters_[k];
    f.SetParams(minC, beta);
    outParams[k] = f.Filter(val, dt);
  }

  if (outTelemetryJson) {
    *outTelemetryJson = {
        {"active", true},
        {"fps", pps_},
        {"faceDetected", true},
        {"confidence", 0.99f},
        {"headYaw", std::round(yawDeg * 10.0f) / 10.0f},
        {"headPitch", std::round(pitchDeg * 10.0f) / 10.0f},
        {"headRoll", std::round(rollDeg * 10.0f) / 10.0f},
        {"jawOpen", std::round(outParams["ParamMouthOpenY"] * 100.0f) / 100.0f},
        {"eyeBlinkL", std::round(ClampF(1.0f - outParams["ParamEyeLOpen"], 0.0f, 1.0f) * 100.0f) / 100.0f},
        {"eyeBlinkR", std::round(ClampF(1.0f - outParams["ParamEyeROpen"], 0.0f, 1.0f) * 100.0f) / 100.0f},
    };
  }
  return true;
}

}  // namespace qitide
