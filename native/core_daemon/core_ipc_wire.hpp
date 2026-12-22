#pragma once

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace langrig::ipc {

constexpr uint8_t kChannelJsonRpc = 0x01;
constexpr uint8_t kChannelParamFrame = 0x02;
constexpr uint8_t kChannelTrackingFrame = 0x03;
constexpr uint8_t kChannelEvent = 0x04;

constexpr uint32_t kMaxFrameBytes = 16u * 1024u * 1024u;

struct FrameHeader {
  uint32_t length = 0;
  uint8_t channel = 0;
  uint8_t flags = 0;
  uint16_t reserved = 0;
};
static_assert(sizeof(FrameHeader) == 8, "Wire header must be 8 bytes");

inline bool WriteAllHandle(HANDLE h, const void* data, size_t bytes) {
  const auto* p = static_cast<const uint8_t*>(data);
  size_t writtenTotal = 0;
  while (writtenTotal < bytes) {
    DWORD chunk = static_cast<DWORD>(
        (bytes - writtenTotal) > 0x40000000ull ? 0x40000000ull : (bytes - writtenTotal));
    DWORD n = 0;
    if (!::WriteFile(h, p + writtenTotal, chunk, &n, nullptr) || n == 0) {
      return false;
    }
    writtenTotal += n;
  }
  return true;
}

inline bool ReadAllHandle(HANDLE h, void* data, size_t bytes) {
  auto* p = static_cast<uint8_t*>(data);
  size_t readTotal = 0;
  while (readTotal < bytes) {
    DWORD chunk = static_cast<DWORD>(
        (bytes - readTotal) > 0x40000000ull ? 0x40000000ull : (bytes - readTotal));
    DWORD n = 0;
    if (!::ReadFile(h, p + readTotal, chunk, &n, nullptr) || n == 0) {
      return false;
    }
    readTotal += n;
  }
  return true;
}

inline bool SendFrame(HANDLE h, uint8_t channel, const void* payload, size_t len, uint8_t flags = 0) {
  if (len > kMaxFrameBytes) return false;
  FrameHeader hdr;
  hdr.length = static_cast<uint32_t>(len);
  hdr.channel = channel;
  hdr.flags = flags;
  hdr.reserved = 0;
  if (!WriteAllHandle(h, &hdr, sizeof(hdr))) return false;
  if (len > 0 && !WriteAllHandle(h, payload, len)) return false;
  return true;
}

inline bool RecvFrame(HANDLE h, FrameHeader& outHdr, std::vector<uint8_t>& outPayload) {
  if (!ReadAllHandle(h, &outHdr, sizeof(outHdr))) return false;
  if (outHdr.length > kMaxFrameBytes) return false;
  outPayload.resize(outHdr.length);
  if (outHdr.length > 0 && !ReadAllHandle(h, outPayload.data(), outHdr.length)) return false;
  return true;
}

inline std::vector<uint8_t> EncodeParamFrame(
    uint64_t timestampUs,
    bool resetOthers,
    const std::unordered_map<std::string, float>& params) {
  std::vector<uint8_t> buf;
  buf.reserve(12 + params.size() * 24);
  auto pushBytes = [&](const void* p, size_t n) {
    const size_t off = buf.size();
    buf.resize(off + n);
    std::memcpy(buf.data() + off, p, n);
  };
  const uint16_t flags = resetOthers ? 1u : 0u;
  const uint16_t count = static_cast<uint16_t>(params.size() > 65535u ? 65535u : params.size());
  pushBytes(&timestampUs, 8);
  pushBytes(&flags, 2);
  pushBytes(&count, 2);
  uint16_t written = 0;
  for (const auto& [k, v] : params) {
    if (written >= count) break;
    const uint16_t kLen = static_cast<uint16_t>(k.size() > 65535u ? 65535u : k.size());
    pushBytes(&kLen, 2);
    pushBytes(k.data(), kLen);
    pushBytes(&v, 4);
    written++;
  }
  return buf;
}

inline bool DecodeParamFrame(
    const uint8_t* data,
    size_t len,
    uint64_t& outTimestampUs,
    bool& outResetOthers,
    std::unordered_map<std::string, float>& outParams) {
  outParams.clear();
  if (len < 12) return false;
  size_t off = 0;
  std::memcpy(&outTimestampUs, data + off, 8); off += 8;
  uint16_t flags = 0, count = 0;
  std::memcpy(&flags, data + off, 2); off += 2;
  std::memcpy(&count, data + off, 2); off += 2;
  outResetOthers = (flags & 1u) != 0;
  for (uint16_t i = 0; i < count; ++i) {
    if (off + 2 > len) return false;
    uint16_t kLen = 0;
    std::memcpy(&kLen, data + off, 2); off += 2;
    if (off + kLen + 4 > len) return false;
    std::string key(reinterpret_cast<const char*>(data + off), kLen);
    off += kLen;
    float val = 0.0f;
    std::memcpy(&val, data + off, 4); off += 4;
    outParams[std::move(key)] = val;
  }
  return true;
}

}  // namespace langrig::ipc
