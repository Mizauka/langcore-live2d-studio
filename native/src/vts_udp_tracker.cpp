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
#include <cstring>
#include <string_view>

namespace qitide {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr uint16_t kPreferredListenPort = 11125;

// Compact fixed-index ARKit 52 blendshape table (zero per-packet std::string / map allocations!)
enum class ArkBs : uint8_t {
  EyeBlinkLeft = 0,
  EyeBlinkRight,
  EyeWideLeft,
  EyeWideRight,
  EyeLookOutLeft,
  EyeLookInLeft,
  EyeLookUpLeft,
  EyeLookDownLeft,
  EyeLookInRight,
  EyeLookOutRight,
  EyeLookUpRight,
  EyeLookDownRight,
  EyeSquintLeft,
  EyeSquintRight,
  BrowInnerUp,
  BrowOuterUpLeft,
  BrowOuterUpRight,
  BrowDownLeft,
  BrowDownRight,
  JawOpen,
  JawLeft,
  JawRight,
  JawForward,
  MouthClose,
  MouthSmileLeft,
  MouthSmileRight,
  MouthFrownLeft,
  MouthFrownRight,
  MouthPucker,
  MouthFunnel,
  MouthStretchLeft,
  MouthStretchRight,
  MouthDimpleLeft,
  MouthDimpleRight,
  MouthLeft,
  MouthRight,
  MouthPressLeft,
  MouthPressRight,
  MouthRollUpper,
  MouthRollLower,
  MouthShrugLower,
  MouthShrugUpper,
  MouthUpperUpLeft,
  MouthUpperUpRight,
  MouthLowerDownLeft,
  MouthLowerDownRight,
  NoseSneerLeft,
  NoseSneerRight,
  TongueOut,
  CheekSquintLeft,
  CheekSquintRight,
  CheekPuff,
  COUNT
};

static_assert(static_cast<size_t>(ArkBs::COUNT) == VtsUdpTracker::kArkBsCount,
              "ArkBs count must match VtsUdpTracker::kArkBsCount");

constexpr std::array<const char*, VtsUdpTracker::kArkBsCount> kArkBsNames = {{
    "eyeBlinkLeft",       "eyeBlinkRight",      "eyeWideLeft",        "eyeWideRight",
    "eyeLookOutLeft",     "eyeLookInLeft",      "eyeLookUpLeft",      "eyeLookDownLeft",
    "eyeLookInRight",     "eyeLookOutRight",    "eyeLookUpRight",     "eyeLookDownRight",
    "eyeSquintLeft",      "eyeSquintRight",     "browInnerUp",        "browOuterUpLeft",
    "browOuterUpRight",   "browDownLeft",       "browDownRight",      "jawOpen",
    "jawLeft",            "jawRight",           "jawForward",         "mouthClose",
    "mouthSmileLeft",     "mouthSmileRight",    "mouthFrownLeft",     "mouthFrownRight",
    "mouthPucker",        "mouthFunnel",        "mouthStretchLeft",   "mouthStretchRight",
    "mouthDimpleLeft",    "mouthDimpleRight",   "mouthLeft",          "mouthRight",
    "mouthPressLeft",     "mouthPressRight",    "mouthRollUpper",     "mouthRollLower",
    "mouthShrugLower",    "mouthShrugUpper",    "mouthUpperUpLeft",   "mouthUpperUpRight",
    "mouthLowerDownLeft", "mouthLowerDownRight","noseSneerLeft",      "noseSneerRight",
    "tongueOut",          "cheekSquintLeft",    "cheekSquintRight",   "cheekPuff",
}};

int ArkBsIndexFromKey(std::string_view raw) {
  static const auto kMap = []() {
    std::unordered_map<std::string_view, int> m;
    m.reserve(VtsUdpTracker::kArkBsCount * 2);
    for (size_t i = 0; i < VtsUdpTracker::kArkBsCount; ++i) {
      m.emplace(kArkBsNames[i], static_cast<int>(i));
    }
    return m;
  }();
  if (raw.empty() || raw.size() >= 48) return -1;
  char buf[48];
  std::memcpy(buf, raw.data(), raw.size());
  buf[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(buf[0])));
  auto it = kMap.find(std::string_view(buf, raw.size()));
  return it != kMap.end() ? it->second : -1;
}

enum class VtsFilterClass : uint8_t {
  Default = 0,
  Eye = 1,
  EyeDiff = 2,
  Mouth = 3,
  BodyPos = 4,
};

struct VtsChannelDef {
  langrig::ParamId paramId;
  VtsFilterClass cls;
  float deadband;
};

constexpr std::array<VtsChannelDef, VtsUdpTracker::kVtsChannelCount> kVtsChannels = {{
    {langrig::ParamId::ParamAngleX, VtsFilterClass::Default, 0.08f},
    {langrig::ParamId::ParamAngleY, VtsFilterClass::Default, 0.08f},
    {langrig::ParamId::ParamAngleZ, VtsFilterClass::Default, 0.08f},
    {langrig::ParamId::ParamBodyAngleX, VtsFilterClass::Default, 0.06f},
    {langrig::ParamId::ParamBodyAngleY, VtsFilterClass::Default, 0.06f},
    {langrig::ParamId::ParamBodyAngleZ, VtsFilterClass::Default, 0.06f},
    {langrig::ParamId::ParamBodyPosX, VtsFilterClass::BodyPos, 0.006f},
    {langrig::ParamId::ParamBodyPosY, VtsFilterClass::BodyPos, 0.006f},
    {langrig::ParamId::ParamBodyPosZ, VtsFilterClass::BodyPos, 0.006f},
    {langrig::ParamId::ParamEyeLOpen, VtsFilterClass::Eye, 0.006f},
    {langrig::ParamId::ParamEyeROpen, VtsFilterClass::Eye, 0.006f},
    {langrig::ParamId::ParamEyeLSmile, VtsFilterClass::Eye, 0.006f},
    {langrig::ParamId::ParamEyeRSmile, VtsFilterClass::Eye, 0.006f},
    {langrig::ParamId::ParamEyeBallX, VtsFilterClass::Eye, 0.006f},
    {langrig::ParamId::ParamEyeBallY, VtsFilterClass::Eye, 0.006f},
    {langrig::ParamId::ParamEyeBallDiffX, VtsFilterClass::EyeDiff, 0.006f},
    {langrig::ParamId::ParamEyeBallDiffY, VtsFilterClass::EyeDiff, 0.006f},
    {langrig::ParamId::ParamBrowLY, VtsFilterClass::Default, 0.008f},
    {langrig::ParamId::ParamBrowRY, VtsFilterClass::Default, 0.008f},
    {langrig::ParamId::ParamBrowLAngle, VtsFilterClass::Default, 0.008f},
    {langrig::ParamId::ParamBrowRAngle, VtsFilterClass::Default, 0.008f},
    {langrig::ParamId::ParamBrowLForm, VtsFilterClass::Default, 0.008f},
    {langrig::ParamId::ParamBrowRForm, VtsFilterClass::Default, 0.008f},
    {langrig::ParamId::ParamMouthOpenY, VtsFilterClass::Mouth, 0.006f},
    {langrig::ParamId::ParamMouthForm, VtsFilterClass::Mouth, 0.006f},
    {langrig::ParamId::ParamMouthFunnel, VtsFilterClass::Mouth, 0.006f},
    {langrig::ParamId::ParamMouthPucker, VtsFilterClass::Mouth, 0.006f},
    {langrig::ParamId::ParamMouthX, VtsFilterClass::Mouth, 0.006f},
    {langrig::ParamId::ParamMouthTongueOut, VtsFilterClass::Mouth, 0.006f},
    {langrig::ParamId::ParamMouthPress, VtsFilterClass::Mouth, 0.006f},
    {langrig::ParamId::ParamMouthShrug, VtsFilterClass::Mouth, 0.006f},
    {langrig::ParamId::ParamMouthUpperUp, VtsFilterClass::Mouth, 0.006f},
    {langrig::ParamId::ParamMouthLowerDown, VtsFilterClass::Mouth, 0.006f},
    {langrig::ParamId::ParamNoseSneer, VtsFilterClass::Default, 0.008f},
    {langrig::ParamId::ParamCheekPuff, VtsFilterClass::Default, 0.008f},
    {langrig::ParamId::ParamCheek, VtsFilterClass::Default, 0.008f},
}};

inline float ClampF(float v, float lo, float hi) {
  if (!std::isfinite(v)) return (lo <= 0.0f && hi >= 0.0f) ? 0.0f : lo;
  return std::max(lo, std::min(hi, v));
}

inline float ApplyDeadzone(float v, float dz) {
  if (std::fabs(v) <= dz) return 0.0f;
  return v > 0.0f ? (v - dz) : (v + dz);
}

inline float WrapAngleDeltaDeg(float deg) {
  if (!std::isfinite(deg)) return 0.0f;
  float w = std::fmod(std::fmod(deg + 180.0f, 360.0f) + 360.0f, 360.0f) - 180.0f;
  return w == 0.0f ? 0.0f : w;
}

inline float ReadBs(const std::array<float, VtsUdpTracker::kArkBsCount>& bs, ArkBs id) {
  const float v = bs[static_cast<size_t>(id)];
  return std::isfinite(v) ? ClampF(v, 0.0f, 1.0f) : 0.0f;
}

inline float SuppressFloor(float value, float floorVal) {
  if (value <= floorVal) return 0.0f;
  return ClampF((value - floorVal) / std::max(1e-4f, 1.0f - floorVal), 0.0f, 1.0f);
}

inline uint64_t NowTickMs() {
  return static_cast<uint64_t>(GetTickCount64());
}

bool HasActiveHotkeyInRawJson(const char* data, int len) {
  if (!data || len <= 0) return false;
  const std::string_view sv(data, static_cast<size_t>(len));
  size_t pos = sv.find("\"Hotkey\"");
  if (pos == std::string_view::npos) pos = sv.find("\"hotkey\"");
  if (pos == std::string_view::npos) return false;
  pos = sv.find(':', pos);
  if (pos == std::string_view::npos) return false;
  ++pos;
  while (pos < sv.size() && (sv[pos] == ' ' || sv[pos] == '\t')) ++pos;
  return pos < sv.size() && sv[pos] >= '1' && sv[pos] <= '8';
}

}  // namespace

float OneEuroFilterCpp::Alpha(float cutoff, float dt) {
  const float safeDt = std::max(1e-5f, dt);
  const float tau = 1.0f / (2.0f * kPi * std::max(0.01f, cutoff));
  return 1.0f / (1.0f + tau / safeDt);
}

float OneEuroFilterCpp::Filter(float x, float dt) {
  if (!hasPrev_) {
    hasPrev_ = true;
    xPrev_ = x;
    return x;
  }
  const float safeDt = std::max(1e-5f, dt);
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
    connectedAtomic_.store(false, std::memory_order_release);
    CloseSocketLocked();
  }
  if (worker_.joinable()) {
    worker_.join();
  }
  WSACleanup();
}

void VtsUdpTracker::ResetFiltersLocked() {
  for (auto& f : channelFilters_) f.Reset();
  channelActive_.fill(0);
  settleCounter_.fill(0);
  hasEmittedAny_ = false;
  hasSolvedTargets_ = false;
  filterAccumDt_ = 0.0f;
  fastMotionHoldSec_ = 0.0f;
  filterHzWindowStartMs_ = 0;
  filterStepsInWindow_ = 0;
  filterHz_ = 0;
  hasPrevTargetSnapshot_ = false;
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
  connectedAtomic_.store(true, std::memory_order_release);
  lastError_.clear();
  hasPacket_ = false;
  hasUnreadRawJson_ = false;
  latestPacketSeq_ = 0;
  solvedPacketSeq_ = 0;
  lastPacketTickMs_ = 0;
  packetsInWindow_ = 0;
  pps_ = 0;
  parsedInWindow_ = 0;
  parsedPps_ = 0;
  ResetFiltersLocked();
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
  connectedAtomic_.store(false, std::memory_order_release);
  hasPacket_ = false;
  hasUnreadRawJson_ = false;
  latestPacketSeq_ = 0;
  solvedPacketSeq_ = 0;
  lastPacketTickMs_ = 0;
  packetsInWindow_ = 0;
  pps_ = 0;
  parsedInWindow_ = 0;
  parsedPps_ = 0;
  lastError_.clear();
  ResetFiltersLocked();
  CloseSocketLocked();
}

void VtsUdpTracker::Calibrate() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!hasPacket_) {
    calibration_ = {};
    ResetFiltersLocked();
    return;
  }
  const auto& bs = latestPacket_.bs;
  calibration_.yaw = latestPacket_.rotation.x;
  calibration_.pitch = latestPacket_.rotation.y;
  calibration_.roll = latestPacket_.rotation.z;
  calibration_.posX = latestPacket_.position.x;
  calibration_.posY = latestPacket_.position.y;
  calibration_.posZ = latestPacket_.position.z;
  calibration_.jawOpen = ReadBs(bs, ArkBs::JawOpen);
  calibration_.eyeLeftPitch = latestPacket_.eyeLeft.x;
  calibration_.eyeLeftYaw = latestPacket_.eyeLeft.y;
  calibration_.eyeRightPitch = latestPacket_.eyeRight.x;
  calibration_.eyeRightYaw = latestPacket_.eyeRight.y;
  calibration_.bsGazeLX =
      (ReadBs(bs, ArkBs::EyeLookOutLeft) - ReadBs(bs, ArkBs::EyeLookInLeft)) * 1.8f;
  calibration_.bsGazeLY =
      (ReadBs(bs, ArkBs::EyeLookUpLeft) - ReadBs(bs, ArkBs::EyeLookDownLeft)) * 1.25f;
  calibration_.bsGazeRX =
      (ReadBs(bs, ArkBs::EyeLookInRight) - ReadBs(bs, ArkBs::EyeLookOutRight)) * 1.8f;
  calibration_.bsGazeRY =
      (ReadBs(bs, ArkBs::EyeLookUpRight) - ReadBs(bs, ArkBs::EyeLookDownRight)) * 1.25f;
  lastOpenEyeLX_ = lastOpenEyeLY_ = lastOpenEyeRX_ = lastOpenEyeRY_ = 0.0f;
  hasLastOpenEye_ = true;
  ResetFiltersLocked();
}

void VtsUdpTracker::SetConfig(const VtsTrackerConfig& cfg) {
  std::lock_guard<std::mutex> lock(mutex_);
  config_ = cfg;
  configDirty_ = true;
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
  st.parsedPps = receiving ? parsedPps_ : 0;
  st.filterHz = receiving ? filterHz_ : 0;
  st.adaptiveTier = adaptiveTier_.load(std::memory_order_relaxed);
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
      {"parsedPps", st.parsedPps},
      {"filterHz", st.filterHz},
      {"adaptiveTier", st.adaptiveTier},
      {"pcIps", st.pcIps},
      {"lastError", st.lastError.empty() ? nlohmann::json(nullptr) : nlohmann::json(st.lastError)},
      {"faceFound", st.faceFound},
  };
}

bool VtsUdpTracker::ConsumeLatestRawPacketJson(nlohmann::json& outPacket) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!hasUnreadRawJson_ || !hasPacket_) return false;
  nlohmann::json bsOut = nlohmann::json::object();
  for (size_t i = 0; i < kArkBsCount; ++i) {
    bsOut[kArkBsNames[i]] = latestPacket_.bs[i];
  }
  outPacket = {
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
  hasUnreadRawJson_ = false;
  return true;
}

void VtsUdpTracker::WorkerLoop() {
  // Keep VTS UDP socket reception responsive even when a 3D game + OBS encoder saturate CPU cores
  ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
  uint64_t lastKeepaliveMs = 0;
  uint64_t lastParsedTickMs = 0;
  uint64_t adaptiveParseIntervalMs = 33;  // ~30 Hz nominal (22ms ~45 Hz burst, 40ms ~25 Hz still)
  int stillPacketStreak = 0;
  bool hasPrevParsed = false;
  RawPacket prevParsed;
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
      lastParsedTickMs = 0;
      adaptiveParseIntervalMs = 33;
      stillPacketStreak = 0;
      hasPrevParsed = false;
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
    int n = recvfrom(sock, buf, sizeof(buf) - 1, 0, reinterpret_cast<sockaddr*>(&sender), &senderLen);
    if (n <= 0) {
      std::lock_guard<std::mutex> lock(mutex_);
      const uint64_t tick = NowTickMs();
      if (tick - ppsWindowStartMs_ >= 1000) {
        pps_ = packetsInWindow_;
        parsedPps_ = parsedInWindow_;
        packetsInWindow_ = 0;
        parsedInWindow_ = 0;
        ppsWindowStartMs_ = tick;
      }
      continue;
    }

    // Drain any queued UDP backlog so we always keep the freshest packet with zero queue lag
    int batchPackets = 1;
    bool batchHasHotkey = HasActiveHotkeyInRawJson(buf, n);
    u_long pendingBytes = 0;
    for (int drain = 0; drain < 32 && ioctlsocket(sock, FIONREAD, &pendingBytes) == 0 && pendingBytes > 0; ++drain) {
      senderLen = sizeof(sender);
      const int m = recvfrom(sock, buf, sizeof(buf) - 1, 0, reinterpret_cast<sockaddr*>(&sender), &senderLen);
      if (m <= 0) break;
      n = m;
      ++batchPackets;
      if (!batchHasHotkey && HasActiveHotkeyInRawJson(buf, n)) {
        batchHasHotkey = true;
      }
    }

    const uint64_t recvTick = NowTickMs();
    const int adaptTier = adaptiveTier_.load(std::memory_order_relaxed);
    const bool shouldParse =
        (adaptTier == 0) || !hasPrevParsed || batchHasHotkey ||
        (recvTick - lastParsedTickMs >= adaptiveParseIntervalMs);

    if (!shouldParse) {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!connected_) continue;
      lastPacketTickMs_ = recvTick;
      packetsInWindow_ += batchPackets;
      if (recvTick - ppsWindowStartMs_ >= 1000) {
        pps_ = packetsInWindow_;
        parsedPps_ = parsedInWindow_;
        packetsInWindow_ = 0;
        parsedInWindow_ = 0;
        ppsWindowStartMs_ = recvTick;
      }
      continue;
    }

    buf[n] = '\0';
    nlohmann::json j = nlohmann::json::parse(buf, buf + n, nullptr, false);
    if (j.is_discarded() || !j.is_object()) continue;

    auto getObjPtr = [&](const char* a, const char* b) -> const nlohmann::json* {
      auto it = j.find(a);
      if (it != j.end() && it->is_object()) return &(*it);
      it = j.find(b);
      if (it != j.end() && it->is_object()) return &(*it);
      return nullptr;
    };
    auto readFloat = [](const nlohmann::json* o, const char* k, float def = 0.0f) -> float {
      if (!o) return def;
      auto it = o->find(k);
      if (it != o->end() && it->is_number()) return it->get<float>();
      return def;
    };

    RawPacket pkt;
    pkt.receivedTickMs = recvTick;
    pkt.timestampMs = j.value("Timestamp", j.value("timestamp", recvTick));
    pkt.hotkey = j.value("Hotkey", j.value("hotkey", -1));
    pkt.faceFound = j.value("FaceFound", j.value("faceFound", false));

    const auto* rot = getObjPtr("Rotation", "rotation");
    pkt.rotation = {readFloat(rot, "x"), readFloat(rot, "y"), readFloat(rot, "z")};
    const auto* pos = getObjPtr("Position", "position");
    pkt.position = {readFloat(pos, "x"), readFloat(pos, "y"), readFloat(pos, "z")};

    const auto* eyeL = getObjPtr("EyeLeft", "eyeLeft");
    pkt.eyeLeft = {readFloat(eyeL, "x"), readFloat(eyeL, "y"), readFloat(eyeL, "z")};
    pkt.hasEyeLeft = std::fabs(pkt.eyeLeft.x) > 1e-4f || std::fabs(pkt.eyeLeft.y) > 1e-4f;

    const auto* eyeR = getObjPtr("EyeRight", "eyeRight");
    pkt.eyeRight = {readFloat(eyeR, "x"), readFloat(eyeR, "y"), readFloat(eyeR, "z")};
    pkt.hasEyeRight = std::fabs(pkt.eyeRight.x) > 1e-4f || std::fabs(pkt.eyeRight.y) > 1e-4f;

    const nlohmann::json* rawBs = nullptr;
    if (auto it = j.find("BlendShapes"); it != j.end()) rawBs = &(*it);
    else if (auto it2 = j.find("blendShapes"); it2 != j.end()) rawBs = &(*it2);

    if (rawBs && rawBs->is_array()) {
      for (const auto& item : *rawBs) {
        if (!item.is_object()) continue;
        auto kit = item.find("k");
        if (kit == item.end() || !kit->is_string()) continue;
        const int idx = ArkBsIndexFromKey(kit->get_ref<const std::string&>());
        if (idx < 0) continue;
        auto vit = item.find("v");
        pkt.bs[static_cast<size_t>(idx)] = (vit != item.end() && vit->is_number()) ? vit->get<float>() : 0.0f;
      }
    } else if (rawBs && rawBs->is_object()) {
      for (auto it = rawBs->begin(); it != rawBs->end(); ++it) {
        if (!it.value().is_number()) continue;
        const int idx = ArkBsIndexFromKey(it.key());
        if (idx < 0) continue;
        pkt.bs[static_cast<size_t>(idx)] = it.value().get<float>();
      }
    }

    // Adaptive tracking sample cadence: 25 Hz still / 30 Hz normal / 45 Hz fast blinks & speech
    lastParsedTickMs = recvTick;
    if (hasPrevParsed) {
      const float rotDelta =
          std::fabs(pkt.rotation.x - prevParsed.rotation.x) +
          std::fabs(pkt.rotation.y - prevParsed.rotation.y) +
          std::fabs(pkt.rotation.z - prevParsed.rotation.z);
      const float posDelta =
          std::fabs(pkt.position.x - prevParsed.position.x) +
          std::fabs(pkt.position.y - prevParsed.position.y) +
          std::fabs(pkt.position.z - prevParsed.position.z);
      const float eyeDelta = std::max({
          std::fabs(pkt.bs[static_cast<size_t>(ArkBs::EyeBlinkLeft)] - prevParsed.bs[static_cast<size_t>(ArkBs::EyeBlinkLeft)]),
          std::fabs(pkt.bs[static_cast<size_t>(ArkBs::EyeBlinkRight)] - prevParsed.bs[static_cast<size_t>(ArkBs::EyeBlinkRight)]),
          std::fabs(pkt.eyeLeft.x - prevParsed.eyeLeft.x) * 0.045f,
          std::fabs(pkt.eyeLeft.y - prevParsed.eyeLeft.y) * 0.045f,
      });
      const float mouthDelta = std::max({
          std::fabs(pkt.bs[static_cast<size_t>(ArkBs::JawOpen)] - prevParsed.bs[static_cast<size_t>(ArkBs::JawOpen)]),
          std::fabs(pkt.bs[static_cast<size_t>(ArkBs::MouthSmileLeft)] - prevParsed.bs[static_cast<size_t>(ArkBs::MouthSmileLeft)]),
          std::fabs(pkt.bs[static_cast<size_t>(ArkBs::MouthSmileRight)] - prevParsed.bs[static_cast<size_t>(ArkBs::MouthSmileRight)]),
          std::fabs(pkt.bs[static_cast<size_t>(ArkBs::MouthFunnel)] - prevParsed.bs[static_cast<size_t>(ArkBs::MouthFunnel)]),
          std::fabs(pkt.bs[static_cast<size_t>(ArkBs::TongueOut)] - prevParsed.bs[static_cast<size_t>(ArkBs::TongueOut)]),
      });
      const float exprDelta = std::max(eyeDelta, mouthDelta);
      if (adaptTier == 0) {
        adaptiveParseIntervalMs = 0;  // Full 1:1 packet parse (zero skipping)
        stillPacketStreak = 0;
      } else if (adaptTier == 2) {
        // Eco tier: lower parse ceiling and deeper resting sleep
        if (rotDelta > 2.2f || exprDelta > 0.08f || posDelta > 0.45f) {
          adaptiveParseIntervalMs = 33;  // ~30 Hz active
          stillPacketStreak = 0;
        } else if (rotDelta > 0.55f || exprDelta > 0.028f || posDelta > 0.16f) {
          adaptiveParseIntervalMs = 50;  // ~20 Hz gentle
          stillPacketStreak = 0;
        } else {
          if (++stillPacketStreak >= 8) {
            adaptiveParseIntervalMs = 85;  // ~12 Hz deep resting
          }
        }
      } else {
        if (rotDelta > 1.8f || exprDelta > 0.06f || posDelta > 0.35f) {
          adaptiveParseIntervalMs = 22;  // ~45 Hz burst for rapid speech / blinks / flicks
          stillPacketStreak = 0;
        } else if (rotDelta > 0.35f || exprDelta > 0.018f || posDelta > 0.10f) {
          adaptiveParseIntervalMs = 33;  // ~30 Hz standard tracking
          stillPacketStreak = 0;
        } else {
          if (++stillPacketStreak >= 10) {
            adaptiveParseIntervalMs = 40;  // ~25 Hz relaxed resting cadence
          }
        }
      }
    }
    prevParsed = pkt;
    hasPrevParsed = true;

    std::lock_guard<std::mutex> lock(mutex_);
    if (!connected_) continue;
    lastPacketTickMs_ = recvTick;
    packetsInWindow_ += batchPackets;
    parsedInWindow_++;
    if (recvTick - ppsWindowStartMs_ >= 1000) {
      pps_ = packetsInWindow_;
      parsedPps_ = parsedInWindow_;
      packetsInWindow_ = 0;
      parsedInWindow_ = 0;
      ppsWindowStartMs_ = recvTick;
    }
    if (pkt.hasEyeLeft || pkt.hasEyeRight) {
      has3DEyeSignal_ = true;
    }
    latestPacket_ = pkt;
    latestPacketSeq_++;
    hasPacket_ = true;
    hasUnreadRawJson_ = true;
  }
}

void VtsUdpTracker::SolvePacketTargetsLocked(const RawPacket& pkt) {
  const bool mirror = config_.mirror;
  const float mirrorSign = mirror ? -1.0f : 1.0f;
  const float screenRightSign = mirror ? 1.0f : -1.0f;
  const float headSens = ClampF(config_.headSensitivity, 0.25f, 2.5f);
  const float eyeSens = ClampF(config_.eyeSensitivity, 0.25f, 2.5f);
  const float mouthSens = ClampF(config_.mouthSensitivity, 0.25f, 2.5f);
  const auto& bs = pkt.bs;

  // 1. Soft-clamped Head Angles (+X screen-right, +Y up, +Z clockwise)
  // Tiny 0.12 deg neutral deadzone eliminates stationary TrueDepth noise at calibrated 0 deg
  // so resting face does not spuriously wake 3D SkullSurface / Head9Axis / EvalBodyPoint trig!
  const float yawDeg = SoftClampCpp(
      ApplyDeadzone(WrapAngleDeltaDeg(pkt.rotation.x - calibration_.yaw) * 1.05f * headSens * screenRightSign, 0.12f),
      30.0f, 0.65f);
  const float pitchDeg = SoftClampCpp(
      ApplyDeadzone(-WrapAngleDeltaDeg(pkt.rotation.y - calibration_.pitch) * 1.05f * headSens, 0.12f),
      30.0f, 0.65f);
  const float rollDeg = SoftClampCpp(
      ApplyDeadzone(WrapAngleDeltaDeg(pkt.rotation.z - calibration_.roll) * 1.0f * headSens * mirrorSign, 0.12f),
      30.0f, 0.65f);

  // 2. 6DoF Body Position & Soft-clamped Body Angles (matches iphoneTracker.ts)
  const float sensGain = 0.55f + 0.45f * headSens;
  const float dxPos = ApplyDeadzone((pkt.position.x - calibration_.posX) * mirrorSign, 0.25f);
  const float dyPos = ApplyDeadzone(pkt.position.y - calibration_.posY, 0.25f);
  const float dzPos = ApplyDeadzone(-(pkt.position.z - calibration_.posZ), 0.25f);
  const float bodyPosX = ClampF(std::tanh((dxPos / 6.0f) * sensGain), -1.0f, 1.0f);
  const float bodyPosY = ClampF(std::tanh((dyPos / 5.0f) * sensGain), -1.0f, 1.0f);
  const float bodyPosZ = ClampF(std::tanh((dzPos / 5.0f) * sensGain), -1.0f, 1.0f);
  const float posLeanX = SoftClampCpp(
      ApplyDeadzone((pkt.position.x - calibration_.posX) * 0.9f * mirrorSign, 0.12f), 8.0f, 0.65f);

  const float bodyAngleX = SoftClampCpp(yawDeg * 0.38f + posLeanX * 0.5f, 15.0f, 0.65f);
  const float bodyAngleY = SoftClampCpp(pitchDeg * 0.24f, 10.0f, 0.65f);
  const float bodyAngleZ = SoftClampCpp(rollDeg * 0.44f + posLeanX * 0.35f, 12.0f, 0.65f);

  // 3. Eyes Open + Wide + Blink-gated 3D Gaze + Differential Vergence (matches iphoneTracker.ts)
  const float vtsBlinkL = ReadBs(bs, ArkBs::EyeBlinkLeft);
  const float vtsBlinkR = ReadBs(bs, ArkBs::EyeBlinkRight);
  const float wideL = std::max(0.0f, ReadBs(bs, ArkBs::EyeWideLeft) - 0.04f);
  const float wideR = std::max(0.0f, ReadBs(bs, ArkBs::EyeWideRight) - 0.04f);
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
    const float bsLX = (ReadBs(bs, ArkBs::EyeLookOutLeft) - ReadBs(bs, ArkBs::EyeLookInLeft)) * 1.8f;
    const float bsLY = (ReadBs(bs, ArkBs::EyeLookUpLeft) - ReadBs(bs, ArkBs::EyeLookDownLeft)) * 1.25f;
    const float bsRX = (ReadBs(bs, ArkBs::EyeLookInRight) - ReadBs(bs, ArkBs::EyeLookOutRight)) * 1.8f;
    const float bsRY = (ReadBs(bs, ArkBs::EyeLookUpRight) - ReadBs(bs, ArkBs::EyeLookDownRight)) * 1.25f;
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
  const float browUpInner = ReadBs(bs, ArkBs::BrowInnerUp);
  const float browUpL = ReadBs(bs, ArkBs::BrowOuterUpLeft);
  const float browUpR = ReadBs(bs, ArkBs::BrowOuterUpRight);
  const float browDownL = ReadBs(bs, ArkBs::BrowDownLeft);
  const float browDownR = ReadBs(bs, ArkBs::BrowDownRight);
  const float rawBrowLY = SoftClampCpp((browUpL * 0.72f + browUpInner * 0.62f - browDownL * 1.05f) * 1.28f, 1.0f, 0.72f);
  const float rawBrowRY = SoftClampCpp((browUpR * 0.72f + browUpInner * 0.62f - browDownR * 1.05f) * 1.28f, 1.0f, 0.72f);
  const float rawBrowLAngle = SoftClampCpp((browUpInner * 0.95f - browDownL) * 0.85f, 1.0f, 0.72f);
  const float rawBrowRAngle = SoftClampCpp((browUpInner * 0.95f - browDownR) * 0.85f, 1.0f, 0.72f);
  const float rawBrowLForm = SoftClampCpp((browUpL + browUpInner * 0.58f - browDownL) * 0.85f, 1.0f, 0.72f);
  const float rawBrowRForm = SoftClampCpp((browUpR + browUpInner * 0.58f - browDownR) * 0.85f, 1.0f, 0.72f);

  // 5. Mouth, Jaw, Shock/Funnel decoupling, TongueOut, Cheek & Eye-Smile
  const float rawJaw = ReadBs(bs, ArkBs::JawOpen);
  const float mouthClose = ReadBs(bs, ArkBs::MouthClose);
  const float effectiveJaw = std::max(0.0f, rawJaw - calibration_.jawOpen * 0.6f - mouthClose * 0.45f);
  float mouthOpenY = effectiveJaw <= 0.055f ? 0.0f : ClampF((effectiveJaw - 0.055f) * 1.65f * mouthSens, 0.0f, 1.0f);

  const float smileL = ReadBs(bs, ArkBs::MouthSmileLeft);
  const float smileR = ReadBs(bs, ArkBs::MouthSmileRight);
  const float smileAvg = (smileL + smileR) * 0.5f;
  const float frownAvg = (ReadBs(bs, ArkBs::MouthFrownLeft) + ReadBs(bs, ArkBs::MouthFrownRight)) * 0.5f;
  const float pucker = ClampF(ReadBs(bs, ArkBs::MouthPucker) * 1.35f * mouthSens, 0.0f, 1.0f);
  const float rawFunnel = ClampF(ReadBs(bs, ArkBs::MouthFunnel) * 1.4f * mouthSens, 0.0f, 1.0f);

  const float eyeWideAvg = (ReadBs(bs, ArkBs::EyeWideLeft) + ReadBs(bs, ArkBs::EyeWideRight)) * 0.5f;
  const float browUpAvg = (browUpInner + 0.5f * (browUpL + browUpR)) * 0.5f;
  const float shockEye = SuppressFloor(eyeWideAvg, 0.12f);
  const float shockBrow = SuppressFloor(browUpAvg, 0.22f);
  const float shockJaw = SuppressFloor(rawJaw, 0.14f);
  const float deliberateGrin = ClampF((smileAvg - 0.30f) / 0.24f, 0.0f, 1.0f);
  const float shockFace = ClampF(shockEye * 1.35f + shockBrow * 0.65f, 0.0f, 1.0f);
  const float shockMouth = ClampF(shockFace * shockJaw * 2.4f, 0.0f, 1.0f) * (1.0f - deliberateGrin);
  const float funnel = ClampF(rawFunnel + shockMouth * 0.42f, 0.0f, 1.0f);

  const float stretchAvg = (SuppressFloor(ReadBs(bs, ArkBs::MouthStretchLeft), 0.03f) +
                            SuppressFloor(ReadBs(bs, ArkBs::MouthStretchRight), 0.03f)) * 0.5f;
  const float dimpleAvg = (SuppressFloor(ReadBs(bs, ArkBs::MouthDimpleLeft), 0.04f) +
                           SuppressFloor(ReadBs(bs, ArkBs::MouthDimpleRight), 0.04f)) * 0.5f;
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
  const float mouthDelta = ReadBs(bs, ArkBs::MouthLeft) - ReadBs(bs, ArkBs::MouthRight);
  const float jawDelta = SuppressFloor(ReadBs(bs, ArkBs::JawLeft), 0.02f) - SuppressFloor(ReadBs(bs, ArkBs::JawRight), 0.02f);
  const float baseMouthX = ClampF((mouthDelta * 1.1f + jawDelta * 0.55f) * screenRightSign, -1.0f, 1.0f);

  const float pressAvg = (ReadBs(bs, ArkBs::MouthPressLeft) + ReadBs(bs, ArkBs::MouthPressRight)) * 0.5f;
  const float rollAvg = (ReadBs(bs, ArkBs::MouthRollUpper) + ReadBs(bs, ArkBs::MouthRollLower)) * 0.5f;
  const float rawPress = std::min(1.0f, std::max(pressAvg, rollAvg) + std::min(pressAvg, rollAvg) * 0.35f);
  const float shrugLower = ReadBs(bs, ArkBs::MouthShrugLower);
  const float shrugSec = std::max(ReadBs(bs, ArkBs::MouthShrugUpper) * 0.85f, ReadBs(bs, ArkBs::JawForward) * 0.75f);
  const float rawShrug = std::min(1.0f, std::max(shrugLower, shrugSec) + std::min(shrugLower, shrugSec) * 0.3f);
  const float upperUpL = ReadBs(bs, ArkBs::MouthUpperUpLeft);
  const float upperUpR = ReadBs(bs, ArkBs::MouthUpperUpRight);
  const float sneerL = ReadBs(bs, ArkBs::NoseSneerLeft);
  const float sneerR = ReadBs(bs, ArkBs::NoseSneerRight);
  const float mouthPress = ClampF(SuppressFloor(rawPress, 0.04f) * 1.25f * mouthSens, 0.0f, 1.0f);
  const float mouthShrug = ClampF(SuppressFloor(rawShrug, 0.05f) * 1.22f * mouthSens, 0.0f, 1.0f);
  const float mouthUpperUp = ClampF(SuppressFloor((upperUpL + upperUpR) * 0.5f, 0.04f) * 1.35f * mouthSens, 0.0f, 1.0f);
  const float mouthLowerDown = ClampF(
      SuppressFloor((ReadBs(bs, ArkBs::MouthLowerDownLeft) + ReadBs(bs, ArkBs::MouthLowerDownRight)) * 0.5f, 0.04f) * 1.3f * mouthSens,
      0.0f, 1.0f);
  const float noseSneer = ClampF(SuppressFloor((sneerL + sneerR) * 0.5f, 0.05f) * 1.35f * mouthSens, 0.0f, 1.0f);
  const float rawAsym = (upperUpL - upperUpR) * 0.65f + (sneerL - sneerR) * 0.35f;
  const float asymMag = ClampF(SuppressFloor(std::fabs(rawAsym), 0.06f) * 0.32f * mouthSens, 0.0f, 1.0f);
  const float asymMouthX = asymMag == 0.0f ? 0.0f : (rawAsym >= 0.0f ? 1.0f : -1.0f) * std::min(0.28f, asymMag) * screenRightSign;
  const float mouthX = SoftClampCpp(baseMouthX + asymMouthX, 1.0f, 0.72f);

  const float rawTongue = ReadBs(bs, ArkBs::TongueOut);
  const float tongueOut = rawTongue <= 0.08f ? 0.0f : ClampF(((rawTongue - 0.08f) / 0.92f) * 1.25f * mouthSens, 0.0f, 1.0f);
  if (tongueOut > 0.001f) {
    const float tt = ClampF((tongueOut - 0.02f) / 0.18f, 0.0f, 1.0f);
    const float tongueFloor = tt * tt * (3.0f - 2.0f * tt) * 0.30f;
    mouthOpenY = std::max(mouthOpenY, tongueFloor);
  }

  const float cheekSquintL = ReadBs(bs, ArkBs::CheekSquintLeft);
  const float cheekSquintR = ReadBs(bs, ArkBs::CheekSquintRight);
  const float cheekSquintAvg = (cheekSquintL + cheekSquintR) * 0.5f;
  const float cheekPuff = ClampF(ReadBs(bs, ArkBs::CheekPuff) * 1.4f, 0.0f, 1.0f);
  const float cheek = ClampF(0.2f + effectiveSmileAvg * 0.45f + cheekPuff * 0.35f + cheekSquintAvg * 0.28f, 0.0f, 0.85f);

  const float eyeSquintL = ReadBs(bs, ArkBs::EyeSquintLeft);
  const float eyeSquintR = ReadBs(bs, ArkBs::EyeSquintRight);
  const float eyeWideL = SuppressFloor(ReadBs(bs, ArkBs::EyeWideLeft), 0.12f);
  const float eyeWideR = SuppressFloor(ReadBs(bs, ArkBs::EyeWideRight), 0.12f);
  const float wideSuppressL = 1.0f - ClampF(eyeWideL * 2.0f, 0.0f, 1.0f) * (1.0f - deliberateGrin);
  const float wideSuppressR = 1.0f - ClampF(eyeWideR * 2.0f, 0.0f, 1.0f) * (1.0f - deliberateGrin);
  const float rawEyeSmileL = ClampF((smileL * 0.45f + eyeSquintL * 0.40f + cheekSquintL * 0.22f) * 0.85f, 0.0f, 0.65f) * wideSuppressL;
  const float rawEyeSmileR = ClampF((smileR * 0.45f + eyeSquintR * 0.40f + cheekSquintR * 0.22f) * 0.85f, 0.0f, 0.65f) * wideSuppressR;

  // Order matches kVtsChannels[0..35] exactly
  targetValues_ = {{
      yawDeg,
      pitchDeg,
      rollDeg,
      bodyAngleX,
      bodyAngleY,
      bodyAngleZ,
      bodyPosX,
      bodyPosY,
      bodyPosZ,
      eyeLOpen,
      eyeROpen,
      mirror ? rawEyeSmileL : rawEyeSmileR,
      mirror ? rawEyeSmileR : rawEyeSmileL,
      gazeX,
      gazeY,
      gazeDiffX,
      gazeDiffY,
      mirror ? rawBrowLY : rawBrowRY,
      mirror ? rawBrowRY : rawBrowLY,
      mirror ? rawBrowLAngle : rawBrowRAngle,
      mirror ? rawBrowRAngle : rawBrowLAngle,
      mirror ? rawBrowLForm : rawBrowRForm,
      mirror ? rawBrowRForm : rawBrowLForm,
      mouthOpenY,
      mouthForm,
      funnel,
      pucker,
      mouthX,
      tongueOut,
      mouthPress,
      mouthShrug,
      mouthUpperUp,
      mouthLowerDown,
      noseSneer,
      cheekPuff,
      cheek,
  }};
}

bool VtsUdpTracker::SampleParametersFast(
    float dt,
    langrig::ParamValues& outParams,
    std::array<uint8_t, langrig::kParamCount>& outMask,
    int* outHotkeyTrigger) {
  if (outHotkeyTrigger) *outHotkeyTrigger = -1;
  outMask.fill(0);
  if (!connectedAtomic_.load(std::memory_order_acquire)) return false;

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
    return true;
  }

  // Re-solve ARKit 52 blendshape targets ONLY when a newly parsed UDP packet arrives (or config changed)!
  const bool needSolve = !hasSolvedTargets_ || (latestPacketSeq_ != solvedPacketSeq_) || configDirty_;
  if (needSolve) {
    SolvePacketTargetsLocked(pkt);
    solvedPacketSeq_ = latestPacketSeq_;
    hasSolvedTargets_ = true;
    configDirty_ = false;
    if (hasPrevTargetSnapshot_) {
      const float headDelta =
          std::fabs(targetValues_[0] - prevTargetSnapshot_[0]) +
          std::fabs(targetValues_[1] - prevTargetSnapshot_[1]) +
          std::fabs(targetValues_[2] - prevTargetSnapshot_[2]);
      const float eyeMouthDelta = std::max({
          std::fabs(targetValues_[9] - prevTargetSnapshot_[9]),
          std::fabs(targetValues_[10] - prevTargetSnapshot_[10]),
          std::fabs(targetValues_[13] - prevTargetSnapshot_[13]),
          std::fabs(targetValues_[14] - prevTargetSnapshot_[14]),
          std::fabs(targetValues_[23] - prevTargetSnapshot_[23]),
          std::fabs(targetValues_[24] - prevTargetSnapshot_[24]),
          std::fabs(targetValues_[25] - prevTargetSnapshot_[25]),
          std::fabs(targetValues_[28] - prevTargetSnapshot_[28]),
      });
      if (headDelta > 1.2f || eyeMouthDelta > 0.045f) {
        fastMotionHoldSec_ = 0.25f;
      }
    }
    prevTargetSnapshot_ = targetValues_;
    hasPrevTargetSnapshot_ = true;
  }

  // Adaptive VTS filter cadence: cap filter output at ~60 Hz during fast blinks/speech/flicks
  // (matching iPhone TrueDepth 60 Hz hardware!) and ~35 Hz during gentle motion. Between steps
  // on 120/144/180 FPS displays, emitted values remain bitwise-identical -> Zero-Submit Skip!
  fastMotionHoldSec_ = std::max(0.0f, fastMotionHoldSec_ - dt);
  filterAccumDt_ += dt;
  const int adaptTier = adaptiveTier_.load(std::memory_order_relaxed);
  const float targetStepSec =
      (adaptTier == 0) ? 0.0f
      : (adaptTier == 2) ? ((fastMotionHoldSec_ > 0.0f) ? 0.022f : 0.042f)
                         : ((fastMotionHoldSec_ > 0.0f) ? 0.0155f : 0.028f);
  if (adaptTier > 0 && hasEmittedAny_ && filterAccumDt_ < targetStepSec) {
    for (size_t i = 0; i < kVtsChannelCount; ++i) {
      const size_t pid = static_cast<size_t>(kVtsChannels[i].paramId);
      outParams.v[pid] = emittedValues_[i];
      outMask[pid] = 1;
    }
    return true;
  }
  const float stepDt = hasEmittedAny_ ? std::min(0.05f, filterAccumDt_) : dt;
  filterAccumDt_ = 0.0f;

  const float smooth = ClampF(config_.smoothing, 0.0f, 0.95f);
  const float baseMinCutoff = 0.85f + (1.0f - smooth) * 4.2f;
  const float baseBeta = 0.03f + (1.0f - smooth) * 0.16f;
  const float deadbandScale = (adaptTier == 0) ? 0.0f : (adaptTier == 2 ? 1.65f : 1.0f);

  bool anyChannelUpdated = false;
  for (size_t i = 0; i < kVtsChannelCount; ++i) {
    const auto& def = kVtsChannels[i];
    const float target = targetValues_[i];
    const float effDeadband = def.deadband * deadbandScale;

    if (!hasEmittedAny_) {
      channelFilters_[i].Seed(target);
      emittedValues_[i] = target;
      channelActive_[i] = (adaptTier == 0) ? 1 : 0;
      settleCounter_[i] = 0;
      anyChannelUpdated = true;
    } else if (adaptTier > 0 && channelActive_[i] == 0) {
      // Settled hysteresis gate: ignore iPhone TrueDepth micro-jitter so resting domains stay bitwise-identical!
      if (std::fabs(target - emittedValues_[i]) > effDeadband) {
        channelActive_[i] = 1;
        settleCounter_[i] = 0;
        const float minC =
            def.cls == VtsFilterClass::Eye ? baseMinCutoff * 1.75f
            : (def.cls == VtsFilterClass::Mouth || def.cls == VtsFilterClass::BodyPos) ? baseMinCutoff * 0.78f
                                                                                       : baseMinCutoff;
        const float beta =
            def.cls == VtsFilterClass::Eye ? baseBeta * 1.9f
            : def.cls == VtsFilterClass::Mouth ? baseBeta * 0.75f
            : def.cls == VtsFilterClass::BodyPos ? baseBeta * 0.72f
                                                 : baseBeta;
        auto& f = channelFilters_[i];
        f.SetParams(minC, beta);
        if (!f.HasPrev()) f.Seed(emittedValues_[i]);
        emittedValues_[i] = f.Filter(target, stepDt);
        anyChannelUpdated = true;
      }
    } else {
      // Active tracking: full continuous One-Euro glide (zero quantization or stepping!)
      const float minC =
          def.cls == VtsFilterClass::Eye ? baseMinCutoff * 1.75f
          : (def.cls == VtsFilterClass::Mouth || def.cls == VtsFilterClass::BodyPos) ? baseMinCutoff * 0.78f
                                                                                     : baseMinCutoff;
      const float beta =
          def.cls == VtsFilterClass::Eye ? baseBeta * 1.9f
          : def.cls == VtsFilterClass::Mouth ? baseBeta * 0.75f
          : def.cls == VtsFilterClass::BodyPos ? baseBeta * 0.72f
                                               : baseBeta;
      auto& f = channelFilters_[i];
      f.SetParams(minC, beta);
      const float prev = emittedValues_[i];
      const float filtered = f.Filter(target, stepDt);
      emittedValues_[i] = filtered;
      anyChannelUpdated = true;
      if (adaptTier > 0 &&
          std::fabs(target - filtered) < effDeadband * 0.35f &&
          std::fabs(filtered - prev) < effDeadband * 0.15f) {
        if (++settleCounter_[i] >= 3) {
          channelActive_[i] = 0;
          settleCounter_[i] = 0;
          f.Seed(filtered);
        }
      } else {
        settleCounter_[i] = 0;
      }
    }

    const size_t pid = static_cast<size_t>(def.paramId);
    outParams.v[pid] = emittedValues_[i];
    outMask[pid] = 1;
  }

  if (anyChannelUpdated) filterStepsInWindow_++;
  if (filterHzWindowStartMs_ == 0) {
    filterHzWindowStartMs_ = now;
  } else if (now - filterHzWindowStartMs_ >= 1000) {
    filterHz_ = filterStepsInWindow_;
    filterStepsInWindow_ = 0;
    filterHzWindowStartMs_ = now;
  }

  hasEmittedAny_ = true;
  return true;
}

bool VtsUdpTracker::SampleParameters(
    float dt,
    std::unordered_map<std::string, float>& outParams,
    int* outHotkeyTrigger,
    nlohmann::json* outTelemetryJson) {
  langrig::ParamValues fastVals;
  std::array<uint8_t, langrig::kParamCount> fastMask{};
  const bool active = SampleParametersFast(dt, fastVals, fastMask, outHotkeyTrigger);
  if (!active) return false;

  bool anyFace = false;
  for (size_t i = 0; i < kVtsChannelCount; ++i) {
    const auto pid = kVtsChannels[i].paramId;
    if (fastMask[static_cast<size_t>(pid)]) {
      outParams[langrig::kParamTable[static_cast<size_t>(pid)].name] = fastVals[pid];
      anyFace = true;
    }
  }

  if (outTelemetryJson) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!anyFace) {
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
    } else {
      *outTelemetryJson = {
          {"active", true},
          {"fps", pps_},
          {"faceDetected", true},
          {"confidence", 0.99f},
          {"headYaw", std::round(targetValues_[0] * 10.0f) / 10.0f},
          {"headPitch", std::round(targetValues_[1] * 10.0f) / 10.0f},
          {"headRoll", std::round(targetValues_[2] * 10.0f) / 10.0f},
          {"jawOpen", std::round(fastVals[langrig::ParamId::ParamMouthOpenY] * 100.0f) / 100.0f},
          {"eyeBlinkL", std::round(ClampF(1.0f - fastVals[langrig::ParamId::ParamEyeLOpen], 0.0f, 1.0f) * 100.0f) / 100.0f},
          {"eyeBlinkR", std::round(ClampF(1.0f - fastVals[langrig::ParamId::ParamEyeROpen], 0.0f, 1.0f) * 100.0f) / 100.0f},
      };
    }
  }
  return true;
}

}  // namespace qitide
