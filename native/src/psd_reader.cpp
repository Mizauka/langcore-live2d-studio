#include "psd_reader.hpp"

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <nlohmann/json.hpp>
#include <numeric>
#include <sstream>
#include <thread>

#include "d3d11_texture_loader.hpp"

namespace qitide {

namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;
using Microsoft::WRL::ComPtr;

constexpr int kPsdCacheFormatVersion = 4;
constexpr uint64_t kMaxParallelUnpackInFlightBytes = 768ull * 1024ull * 1024ull;

// ---------------------------------------------------------------------------
// RAII Win32 Read-Only Memory-Mapped File (zero contiguous heap copy for PSD/PSB)
// ---------------------------------------------------------------------------

class MappedReadOnlyFile {
 public:
  MappedReadOnlyFile() = default;
  ~MappedReadOnlyFile() { Close(); }

  MappedReadOnlyFile(const MappedReadOnlyFile&) = delete;
  MappedReadOnlyFile& operator=(const MappedReadOnlyFile&) = delete;

  bool Open(const fs::path& path, std::string* outError) {
    Close();
    hFile_ = ::CreateFileW(
        path.wstring().c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
        nullptr);
    if (hFile_ == INVALID_HANDLE_VALUE) {
      if (outError) *outError = "PSD_OPEN_FAILED";
      return false;
    }

    LARGE_INTEGER liSize = {};
    if (!::GetFileSizeEx(hFile_, &liSize) || liSize.QuadPart < 26) {
      Close();
      if (outError) *outError = "PSD_FILE_STAT_FAILED";
      return false;
    }
    size_ = static_cast<size_t>(liSize.QuadPart);

    hMap_ = ::CreateFileMappingW(hFile_, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!hMap_) {
      Close();
      if (outError) *outError = "PSD_MMAP_CREATE_FAILED";
      return false;
    }

    void* ptr = ::MapViewOfFile(hMap_, FILE_MAP_READ, 0, 0, 0);
    if (!ptr) {
      Close();
      if (outError) *outError = "PSD_MMAP_VIEW_FAILED";
      return false;
    }
    data_ = static_cast<const uint8_t*>(ptr);
    return true;
  }

  void Close() {
    if (data_) {
      ::UnmapViewOfFile(data_);
      data_ = nullptr;
    }
    if (hMap_) {
      ::CloseHandle(hMap_);
      hMap_ = nullptr;
    }
    if (hFile_ != INVALID_HANDLE_VALUE) {
      ::CloseHandle(hFile_);
      hFile_ = INVALID_HANDLE_VALUE;
    }
    size_ = 0;
  }

  const uint8_t* data() const { return data_; }
  size_t size() const { return size_; }

 private:
  HANDLE hFile_ = INVALID_HANDLE_VALUE;
  HANDLE hMap_ = nullptr;
  const uint8_t* data_ = nullptr;
  size_t size_ = 0;
};

// ---------------------------------------------------------------------------
// Bounded In-Flight Memory Budget Gate for Parallel Layer Extraction
// ---------------------------------------------------------------------------

class MemoryBudgetGate {
 public:
  explicit MemoryBudgetGate(uint64_t limitBytes) : limit_(limitBytes) {}

  void Acquire(uint64_t bytes) {
    std::unique_lock<std::mutex> lock(mu_);
    cv_.wait(lock, [&]() {
      return inFlight_ == 0 || (inFlight_ + bytes <= limit_);
    });
    inFlight_ += bytes;
  }

  void Release(uint64_t bytes) {
    {
      std::lock_guard<std::mutex> lock(mu_);
      inFlight_ = (inFlight_ >= bytes) ? (inFlight_ - bytes) : 0;
    }
    cv_.notify_all();
  }

 private:
  uint64_t limit_ = 0;
  uint64_t inFlight_ = 0;
  std::mutex mu_;
  std::condition_variable cv_;
};

struct ScopedMemoryBudget {
  MemoryBudgetGate& gate;
  uint64_t bytes;
  ScopedMemoryBudget(MemoryBudgetGate& g, uint64_t b) : gate(g), bytes(b) { gate.Acquire(bytes); }
  ~ScopedMemoryBudget() { gate.Release(bytes); }
};

// ---------------------------------------------------------------------------
// Big-Endian Binary Reader Helpers
// ---------------------------------------------------------------------------

uint16_t ReadU16BE(const uint8_t* p) {
  return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

int16_t ReadI16BE(const uint8_t* p) {
  return static_cast<int16_t>(ReadU16BE(p));
}

uint32_t ReadU32BE(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 24) |
         (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) |
         static_cast<uint32_t>(p[3]);
}

int32_t ReadI32BE(const uint8_t* p) {
  return static_cast<int32_t>(ReadU32BE(p));
}

uint64_t ReadU64BE(const uint8_t* p) {
  return (static_cast<uint64_t>(ReadU32BE(p)) << 32) |
         static_cast<uint64_t>(ReadU32BE(p + 4));
}

std::string TrimAscii(std::string s) {
  auto isWs = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\0'; };
  while (!s.empty() && isWs(static_cast<unsigned char>(s.back()))) s.pop_back();
  size_t i = 0;
  while (i < s.size() && isWs(static_cast<unsigned char>(s[i]))) ++i;
  if (i > 0) s.erase(0, i);
  return s;
}

std::string Utf16BEToUtf8(const uint8_t* data, uint32_t charCount) {
  if (charCount == 0) return {};
  std::wstring ws;
  ws.reserve(charCount);
  for (uint32_t i = 0; i < charCount; ++i) {
    wchar_t ch = static_cast<wchar_t>(ReadU16BE(data + i * 2));
    if (ch == 0) break;
    ws.push_back(ch);
  }
  if (ws.empty()) return {};
  const int needed = ::WideCharToMultiByte(
      CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
  if (needed <= 0) return {};
  std::string utf8(static_cast<size_t>(needed), '\0');
  ::WideCharToMultiByte(
      CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), utf8.data(), needed, nullptr, nullptr);
  return utf8;
}

uint64_t Fnv1a64(const std::string& s) {
  uint64_t h = 14695981039346656037ULL;
  for (unsigned char c : s) {
    h ^= c;
    h *= 1099511628211ULL;
  }
  return h;
}

std::string Hex64(uint64_t v) {
  std::ostringstream oss;
  oss << std::hex << std::setfill('0') << std::setw(16) << v;
  return oss.str();
}

std::string SanitizePathToken(const std::string& raw) {
  std::string out;
  out.reserve(raw.size());
  for (unsigned char c : raw) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '_' || c == '-') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('_');
    }
  }
  return out.empty() ? "model" : out;
}

// ---------------------------------------------------------------------------
// Minimal Self-Contained RFC 1950 / RFC 1951 (zlib / DEFLATE) Inflater
// Supports Photoshop/Krita/CSP ZIP (compression = 2) and ZIP+Predict (3).
// ---------------------------------------------------------------------------

struct BitReader {
  const uint8_t* data = nullptr;
  size_t size = 0;
  size_t bytePos = 0;
  uint32_t bitBuf = 0;
  int bitCount = 0;

  void EnsureBits(int n) {
    while (bitCount < n && bytePos < size) {
      bitBuf |= static_cast<uint32_t>(data[bytePos++]) << bitCount;
      bitCount += 8;
    }
  }

  uint32_t ReadBits(int n) {
    EnsureBits(n);
    const uint32_t v = bitBuf & ((1u << n) - 1u);
    bitBuf >>= n;
    bitCount = std::max(0, bitCount - n);
    return v;
  }

  void AlignToByte() {
    const int drop = bitCount & 7;
    bitBuf >>= drop;
    bitCount -= drop;
  }
};

struct HuffTable {
  static constexpr int kMaxBits = 15;
  std::array<int, kMaxBits + 1> count{};
  std::vector<int> symbols;

  bool Build(const uint8_t* lengths, int numSymbols) {
    count.fill(0);
    for (int i = 0; i < numSymbols; ++i) {
      if (lengths[i] > kMaxBits) return false;
      count[lengths[i]]++;
    }
    count[0] = 0;
    std::array<int, kMaxBits + 1> offsets{};
    int total = 0;
    for (int bits = 1; bits <= kMaxBits; ++bits) {
      offsets[bits] = total;
      total += count[bits];
    }
    symbols.assign(static_cast<size_t>(total), 0);
    for (int i = 0; i < numSymbols; ++i) {
      if (lengths[i] != 0) {
        symbols[static_cast<size_t>(offsets[lengths[i]]++)] = i;
      }
    }
    return true;
  }

  int Decode(BitReader& br) const {
    int code = 0;
    int first = 0;
    int index = 0;
    for (int len = 1; len <= kMaxBits; ++len) {
      code |= static_cast<int>(br.ReadBits(1));
      const int c = count[len];
      if (code - c < first) {
        const int idx = index + (code - first);
        if (idx < 0 || static_cast<size_t>(idx) >= symbols.size()) return -1;
        return symbols[static_cast<size_t>(idx)];
      }
      index += c;
      first = (first + c) << 1;
      code <<= 1;
    }
    return -1;
  }
};

bool InflateZlib(const uint8_t* src, size_t srcLen, size_t expectedOut, std::vector<uint8_t>& out) {
  out.clear();
  if (srcLen < 6) return false;
  const uint8_t cmf = src[0];
  const uint8_t flg = src[1];
  if ((cmf & 0x0F) != 8) return false;
  if (((static_cast<uint32_t>(cmf) << 8) + flg) % 31 != 0) return false;
  size_t startOff = 2;
  if ((flg & 0x20) != 0) startOff += 4;
  if (startOff >= srcLen) return false;

  BitReader br{src + startOff, srcLen - startOff, 0, 0, 0};
  out.reserve(expectedOut);

  static constexpr uint16_t kLenBase[29] = {
      3,  4,  5,  6,  7,  8,  9,  10, 11, 13, 15, 17, 19, 23, 27,
      31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
  static constexpr uint8_t kLenExtra[29] = {
      0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
      2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
  static constexpr uint16_t kDistBase[30] = {
      1,    2,    3,    4,    5,    7,    9,    13,   17,   25,
      33,   49,   65,   97,   129,  193,  257,  385,  513,  769,
      1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
  static constexpr uint8_t kDistExtra[30] = {
      0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
      6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
  static constexpr uint8_t kCodeLenOrder[19] = {
      16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

  uint32_t bfinal = 0;
  do {
    bfinal = br.ReadBits(1);
    const uint32_t btype = br.ReadBits(2);
    if (btype == 0) {
      br.AlignToByte();
      const uint16_t len = static_cast<uint16_t>(br.ReadBits(16));
      const uint16_t nlen = static_cast<uint16_t>(br.ReadBits(16));
      if (static_cast<uint16_t>(~len) != nlen) return false;
      for (uint16_t i = 0; i < len; ++i) {
        out.push_back(static_cast<uint8_t>(br.ReadBits(8)));
      }
    } else if (btype == 1 || btype == 2) {
      HuffTable litTable;
      HuffTable distTable;
      if (btype == 1) {
        uint8_t litLens[288];
        for (int i = 0; i <= 143; ++i) litLens[i] = 8;
        for (int i = 144; i <= 255; ++i) litLens[i] = 9;
        for (int i = 256; i <= 279; ++i) litLens[i] = 7;
        for (int i = 280; i <= 287; ++i) litLens[i] = 8;
        uint8_t distLens[32];
        std::memset(distLens, 5, sizeof(distLens));
        litTable.Build(litLens, 288);
        distTable.Build(distLens, 32);
      } else {
        const int hlit = static_cast<int>(br.ReadBits(5)) + 257;
        const int hdist = static_cast<int>(br.ReadBits(5)) + 1;
        const int hclen = static_cast<int>(br.ReadBits(4)) + 4;
        uint8_t codeLens[19] = {};
        for (int i = 0; i < hclen; ++i) {
          codeLens[kCodeLenOrder[i]] = static_cast<uint8_t>(br.ReadBits(3));
        }
        HuffTable codeTable;
        if (!codeTable.Build(codeLens, 19)) return false;

        std::vector<uint8_t> allLens(static_cast<size_t>(hlit + hdist), 0);
        int idx = 0;
        while (idx < hlit + hdist) {
          const int sym = codeTable.Decode(br);
          if (sym < 0) return false;
          if (sym < 16) {
            allLens[static_cast<size_t>(idx++)] = static_cast<uint8_t>(sym);
          } else {
            int repeat = 0;
            uint8_t val = 0;
            if (sym == 16) {
              if (idx == 0) return false;
              val = allLens[static_cast<size_t>(idx - 1)];
              repeat = static_cast<int>(br.ReadBits(2)) + 3;
            } else if (sym == 17) {
              repeat = static_cast<int>(br.ReadBits(3)) + 3;
            } else if (sym == 18) {
              repeat = static_cast<int>(br.ReadBits(7)) + 11;
            } else {
              return false;
            }
            for (int r = 0; r < repeat && idx < hlit + hdist; ++r) {
              allLens[static_cast<size_t>(idx++)] = val;
            }
          }
        }
        if (!litTable.Build(allLens.data(), hlit)) return false;
        if (!distTable.Build(allLens.data() + hlit, hdist)) return false;
      }

      while (true) {
        const int sym = litTable.Decode(br);
        if (sym < 0) return false;
        if (sym < 256) {
          out.push_back(static_cast<uint8_t>(sym));
        } else if (sym == 256) {
          break;
        } else {
          const int lenIdx = sym - 257;
          if (lenIdx < 0 || lenIdx >= 29) return false;
          const int length = kLenBase[lenIdx] + static_cast<int>(br.ReadBits(kLenExtra[lenIdx]));
          const int distSym = distTable.Decode(br);
          if (distSym < 0 || distSym >= 30) return false;
          const size_t dist = static_cast<size_t>(kDistBase[distSym]) + br.ReadBits(kDistExtra[distSym]);
          if (dist == 0 || dist > out.size()) return false;
          for (int k = 0; k < length; ++k) {
            out.push_back(out[out.size() - dist]);
          }
        }
      }
    } else {
      return false;
    }
  } while (!bfinal);

  return true;
}

// ---------------------------------------------------------------------------
// PackBits RLE & Channel Decoding
// ---------------------------------------------------------------------------

void PackBitsDecodeRow(
    const uint8_t* src,
    size_t srcLen,
    uint8_t* dst,
    size_t expectedBytes) {
  size_t pos = 0;
  size_t outPos = 0;
  while (pos < srcLen && outPos < expectedBytes) {
    const int8_t header = static_cast<int8_t>(src[pos++]);
    if (header >= 0) {
      const size_t count = static_cast<size_t>(header) + 1;
      const size_t take = std::min({count, srcLen - pos, expectedBytes - outPos});
      std::memcpy(dst + outPos, src + pos, take);
      pos += take;
      outPos += take;
    } else if (header != -128) {
      const size_t count = static_cast<size_t>(1 - static_cast<int>(header));
      if (pos >= srcLen) break;
      const uint8_t val = src[pos++];
      const size_t take = std::min(count, expectedBytes - outPos);
      std::memset(dst + outPos, val, take);
      outPos += take;
    }
  }
}

bool DecodePsdChannelPlane(
    const uint8_t* data,
    size_t dataLen,
    uint32_t width,
    uint32_t height,
    uint16_t depth,
    bool isPsb,
    std::vector<uint8_t>& outPlane) {
  const size_t pixCount = static_cast<size_t>(width) * height;
  outPlane.assign(pixCount, 0);
  if (pixCount == 0 || dataLen < 2) return true;

  const uint16_t compression = ReadU16BE(data);
  const size_t bytesPerSample = (depth == 16) ? 2 : 1;
  const size_t rowBytes = static_cast<size_t>(width) * bytesPerSample;
  const size_t rawTotal = rowBytes * height;
  std::vector<uint8_t> raw;

  if (compression == 0) {
    const size_t avail = std::min(rawTotal, dataLen - 2);
    raw.assign(data + 2, data + 2 + avail);
    raw.resize(rawTotal, 0);
  } else if (compression == 1) {
    const size_t countSize = isPsb ? 4 : 2;
    const size_t tableBytes = static_cast<size_t>(height) * countSize;
    if (2 + tableBytes > dataLen) return false;
    raw.assign(rawTotal, 0);
    size_t countOff = 2;
    size_t payOff = 2 + tableBytes;
    for (uint32_t y = 0; y < height; ++y) {
      const size_t rLen = isPsb ? ReadU32BE(data + countOff) : ReadU16BE(data + countOff);
      countOff += countSize;
      if (payOff + rLen > dataLen) break;
      PackBitsDecodeRow(data + payOff, rLen, raw.data() + static_cast<size_t>(y) * rowBytes, rowBytes);
      payOff += rLen;
    }
  } else if (compression == 2 || compression == 3) {
    if (!InflateZlib(data + 2, dataLen - 2, rawTotal, raw)) return false;
    raw.resize(rawTotal, 0);
    if (compression == 3) {
      if (bytesPerSample == 1) {
        for (uint32_t y = 0; y < height; ++y) {
          uint8_t* row = raw.data() + static_cast<size_t>(y) * width;
          for (uint32_t x = 1; x < width; ++x) {
            row[x] = static_cast<uint8_t>(row[x] + row[x - 1]);
          }
        }
      } else {
        for (uint32_t y = 0; y < height; ++y) {
          uint8_t* row = raw.data() + static_cast<size_t>(y) * width * 2;
          uint16_t prev = ReadU16BE(row);
          for (uint32_t x = 1; x < width; ++x) {
            const uint16_t delta = ReadU16BE(row + x * 2);
            prev = static_cast<uint16_t>(prev + delta);
            row[x * 2] = static_cast<uint8_t>(prev >> 8);
            row[x * 2 + 1] = static_cast<uint8_t>(prev & 0xFF);
          }
        }
      }
    }
  } else {
    return false;
  }

  if (bytesPerSample == 1) {
    outPlane = std::move(raw);
  } else {
    for (size_t i = 0; i < pixCount; ++i) {
      outPlane[i] = raw[i * 2];
    }
  }
  return true;
}

struct ParsedPsdChannel {
  int16_t id = 0;
  uint64_t dataLen = 0;
};

struct ParsedPsdLayer {
  std::string name;
  std::string blendKey = "norm";
  int32_t top = 0;
  int32_t left = 0;
  int32_t bottom = 0;
  int32_t right = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  bool isGroupDivider = false;
  std::vector<ParsedPsdChannel> channels;
  size_t channelDataOffset = 0;
};

bool IsLongPsbBlockKey(const char key[4]) {
  static constexpr const char* kLongKeys[] = {
      "LMsk", "Lr16", "Lr32", "Layr", "Mt16", "Mt32", "Mtrn",
      "Alph", "FMsk", "lnk2", "FEid", "FXid", "PxSD"};
  for (const char* k : kLongKeys) {
    if (std::memcmp(key, k, 4) == 0) return true;
  }
  return false;
}

bool ParsePsdLayerIndex(
    const uint8_t* buf,
    size_t bufSize,
    uint16_t& outDepth,
    bool& outIsPsb,
    std::vector<ParsedPsdLayer>& outLayers,
    std::string* outError) {
  outLayers.clear();
  if (!buf || bufSize < 26 || std::memcmp(buf, "8BPS", 4) != 0) {
    if (outError) *outError = "PSD_INVALID_SIGNATURE";
    return false;
  }
  const uint16_t version = ReadU16BE(buf + 4);
  if (version != 1 && version != 2) {
    if (outError) *outError = "PSD_UNSUPPORTED_VERSION";
    return false;
  }
  outIsPsb = (version == 2);
  outDepth = ReadU16BE(buf + 22);
  const uint16_t colorMode = ReadU16BE(buf + 24);
  if (colorMode != 3 || (outDepth != 8 && outDepth != 16)) {
    if (outError) *outError = "PSD_UNSUPPORTED_COLOR_OR_DEPTH";
    return false;
  }

  size_t off = 26;
  if (off + 4 > bufSize) return false;
  const uint32_t colorLen = ReadU32BE(buf + off);
  off += 4 + colorLen;

  if (off + 4 > bufSize) return false;
  const uint32_t resLen = ReadU32BE(buf + off);
  off += 4 + resLen;

  const size_t lenBytes = outIsPsb ? 8 : 4;
  if (off + lenBytes > bufSize) return false;
  const uint64_t lmLen = outIsPsb ? ReadU64BE(buf + off) : ReadU32BE(buf + off);
  off += lenBytes;
  if (lmLen == 0) return true;

  if (off + lenBytes > bufSize) return false;
  const uint64_t layerInfoLen = outIsPsb ? ReadU64BE(buf + off) : ReadU32BE(buf + off);
  off += lenBytes;
  if (layerInfoLen == 0) return true;

  if (off + 2 > bufSize) return false;
  const int16_t rawCount = ReadI16BE(buf + off);
  off += 2;
  const int layerCount = std::abs(static_cast<int>(rawCount));

  outLayers.reserve(static_cast<size_t>(layerCount));
  for (int i = 0; i < layerCount; ++i) {
    if (off + 18 > bufSize) {
      if (outError) *outError = "PSD_TRUNCATED_LAYER_RECORD";
      return false;
    }
    ParsedPsdLayer layer;
    layer.top = ReadI32BE(buf + off);
    layer.left = ReadI32BE(buf + off + 4);
    layer.bottom = ReadI32BE(buf + off + 8);
    layer.right = ReadI32BE(buf + off + 12);
    layer.width = layer.right > layer.left ? static_cast<uint32_t>(layer.right - layer.left) : 0;
    layer.height = layer.bottom > layer.top ? static_cast<uint32_t>(layer.bottom - layer.top) : 0;
    const uint16_t numChannels = ReadU16BE(buf + off + 16);
    off += 18;

    const size_t chEntryBytes = outIsPsb ? 10 : 6;
    if (off + static_cast<size_t>(numChannels) * chEntryBytes + 16 > bufSize) {
      if (outError) *outError = "PSD_TRUNCATED_CHANNEL_LIST";
      return false;
    }
    layer.channels.reserve(numChannels);
    for (uint16_t c = 0; c < numChannels; ++c) {
      ParsedPsdChannel ch;
      ch.id = ReadI16BE(buf + off);
      ch.dataLen = outIsPsb ? ReadU64BE(buf + off + 2) : ReadU32BE(buf + off + 2);
      off += chEntryBytes;
      layer.channels.push_back(ch);
    }

    // Blend sig(4) + key(4) + opacity(1) + clip(1) + flags(1) + filler(1) = 12 bytes
    if (std::memcmp(buf + off, "8BIM", 4) == 0) {
      layer.blendKey.assign(reinterpret_cast<const char*>(buf + off + 4), 4);
    }
    off += 12;
    const uint32_t extraLen = ReadU32BE(buf + off);
    off += 4;
    const size_t extraEnd = off + extraLen;
    if (extraEnd > bufSize) {
      if (outError) *outError = "PSD_TRUNCATED_EXTRA_DATA";
      return false;
    }

    // Mask + Blending ranges
    if (off + 4 > extraEnd) return false;
    off += 4 + ReadU32BE(buf + off);
    if (off + 4 > extraEnd) return false;
    off += 4 + ReadU32BE(buf + off);

    // Pascal name padded to 4-byte multiple
    if (off >= extraEnd) return false;
    const uint8_t nameLen = buf[off];
    std::string pascalName;
    if (off + 1 + nameLen <= extraEnd) {
      pascalName.assign(reinterpret_cast<const char*>(buf + off + 1), nameLen);
    }
    off += (1u + nameLen + 3u) & ~3u;

    std::string unicodeName;
    while (off + 12 <= extraEnd) {
      const char* sig = reinterpret_cast<const char*>(buf + off);
      if (std::memcmp(sig, "8BIM", 4) != 0 && std::memcmp(sig, "8B64", 4) != 0) break;
      const char* key = reinterpret_cast<const char*>(buf + off + 4);
      off += 8;
      const bool longBlock = outIsPsb && IsLongPsbBlockKey(key);
      const size_t blkLenSize = longBlock ? 8 : 4;
      if (off + blkLenSize > extraEnd) break;
      const uint64_t blkLen = longBlock ? ReadU64BE(buf + off) : ReadU32BE(buf + off);
      off += blkLenSize;
      const size_t blkStart = off;
      if (blkStart + blkLen > extraEnd) break;

      if (std::memcmp(key, "luni", 4) == 0 && blkLen >= 4) {
        const uint32_t charCount = ReadU32BE(buf + blkStart);
        if (4 + static_cast<size_t>(charCount) * 2 <= blkLen) {
          unicodeName = Utf16BEToUtf8(buf + blkStart + 4, charCount);
        }
      } else if ((std::memcmp(key, "lsct", 4) == 0 || std::memcmp(key, "lsdk", 4) == 0) && blkLen >= 4) {
        const uint32_t sectionType = ReadU32BE(buf + blkStart);
        if (sectionType == 1 || sectionType == 2 || sectionType == 3) {
          layer.isGroupDivider = true;
        }
      }

      off = blkStart + static_cast<size_t>(blkLen);
      if (off + 4 <= extraEnd && (blkLen & 1) != 0) {
        const char* peek = reinterpret_cast<const char*>(buf + off);
        if (std::memcmp(peek, "8BIM", 4) != 0 && std::memcmp(peek, "8B64", 4) != 0) {
          off += 1;
        }
      }
    }

    off = extraEnd;
    layer.name = TrimAscii(!unicodeName.empty() ? unicodeName : pascalName);
    outLayers.push_back(std::move(layer));
  }

  // Record byte offsets of each layer's channel image data
  for (auto& layer : outLayers) {
    layer.channelDataOffset = off;
    for (const auto& ch : layer.channels) {
      if (off + ch.dataLen > bufSize) {
        if (outError) *outError = "PSD_TRUNCATED_CHANNEL_DATA:" + layer.name;
        return false;
      }
      off += static_cast<size_t>(ch.dataLen);
    }
  }
  return true;
}

bool ComputeTightAlphaBounds(
    const std::vector<uint8_t>& planeA,
    uint32_t width,
    uint32_t height,
    uint32_t& outMinX,
    uint32_t& outMinY,
    uint32_t& outMaxX,
    uint32_t& outMaxY) {
  if (width == 0 || height == 0 || planeA.size() < static_cast<size_t>(width) * height) {
    return false;
  }
  uint32_t minX = width;
  uint32_t minY = height;
  uint32_t maxX = 0;
  uint32_t maxY = 0;
  bool any = false;

  const uint8_t* ptr = planeA.data();
  for (uint32_t y = 0; y < height; ++y) {
    const uint8_t* row = ptr + static_cast<size_t>(y) * width;
    // Fast word-skip to detect empty transparent rows without scanning every byte
    uint32_t x = 0;
    while (x + 8 <= width) {
      uint64_t word = 0;
      std::memcpy(&word, row + x, 8);
      if (word != 0) break;
      x += 8;
    }
    while (x < width && row[x] == 0) ++x;
    if (x >= width) continue;

    // Found non-zero pixel in this row
    if (!any) minY = y;
    any = true;
    maxY = y;
    if (x < minX) minX = x;

    // Scan from right edge inward
    uint32_t rx = width;
    while (rx >= 8 && rx > maxX + 1) {
      uint64_t word = 0;
      std::memcpy(&word, row + rx - 8, 8);
      if (word != 0) break;
      rx -= 8;
    }
    while (rx > x && row[rx - 1] == 0) --rx;
    if (rx > 0 && rx - 1 > maxX) maxX = rx - 1;
  }

  if (!any) return false;
  outMinX = minX;
  outMinY = minY;
  outMaxX = maxX;
  outMaxY = maxY;
  return true;
}

bool RectsEqual(const PsdLayerRect& a, const PsdLayerRect& b) {
  return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

}  // namespace

fs::path GetAppPartsCacheRoot() {
  wchar_t envBuf[MAX_PATH * 4] = {};
  if (::GetEnvironmentVariableW(L"LANGRIG_CACHE_DIR", envBuf, ARRAYSIZE(envBuf)) > 0) {
    return fs::path(envBuf) / L"parts";
  }
  if (::GetEnvironmentVariableW(L"LOCALAPPDATA", envBuf, ARRAYSIZE(envBuf)) > 0) {
    return fs::path(envBuf) / L"QiTideLangRigStudio" / L"cache" / L"parts";
  }
  std::error_code ec;
  return fs::temp_directory_path(ec) / L"QiTideLangRigStudio" / L"cache" / L"parts";
}

fs::path ResolveModelPartsCacheDir(
    const std::string& modelId,
    const fs::path& psdPath) {
  std::error_code ec;
  const fs::path canon = fs::weakly_canonical(psdPath, ec);
  const auto u8 = (ec ? psdPath : canon).u8string();
  std::string keyStr(u8.begin(), u8.end());
  std::transform(keyStr.begin(), keyStr.end(), keyStr.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  const std::string folder = SanitizePathToken(modelId) + "_" + Hex64(Fnv1a64(keyStr));
  return GetAppPartsCacheRoot() / fs::u8path(folder);
}

namespace {

bool EnsurePsdPartsCachedImpl(
    const std::string& modelId,
    const fs::path& cacheKeyPath,
    uint64_t psdSize,
    int64_t mtimeTicks,
    const std::function<bool(std::vector<uint8_t>&, std::string*)>* loadPsdBytes,
    const std::vector<PsdPartRequest>& requests,
    bool forceRebuild,
    PsdCacheResult& outResult,
    std::string* outError) {
  outResult = {};
  std::error_code ec;
  if (psdSize < 26) {
    if (outError) *outError = "PSD_FILE_STAT_FAILED";
    return false;
  }

  const fs::path cacheDir = ResolveModelPartsCacheDir(modelId, cacheKeyPath);
  const fs::path partsDir = cacheDir / L"parts";
  const fs::path metaPath = cacheDir / L"cache_meta.json";
  outResult.cacheDir = cacheDir;

  // 1. Fast cache hit check
  if (!forceRebuild && fs::is_regular_file(metaPath, ec)) {
    std::ifstream mfs(metaPath, std::ios::binary);
    json meta = json::parse(mfs, nullptr, false);
    if (!meta.is_discarded() && meta.is_object() &&
        meta.value("formatVersion", 0) == kPsdCacheFormatVersion &&
        meta.value("psdSize", static_cast<uint64_t>(0)) == psdSize &&
        meta.value("psdMtimeTicks", static_cast<int64_t>(-1)) == mtimeTicks &&
        meta.contains("layerBounds") && meta["layerBounds"].is_object() &&
        meta.contains("textureRects") && meta["textureRects"].is_object() &&
        meta.contains("layerBlendKeys") && meta["layerBlendKeys"].is_object()) {
      const auto& lb = meta["layerBounds"];
      const auto& tr = meta["textureRects"];
      const auto& bk = meta["layerBlendKeys"];
      bool allPresent = true;
      uint32_t croppedCount = 0;
      for (const auto& req : requests) {
        const fs::path pngPath = partsDir / fs::u8path(req.partId + ".png");
        if (!fs::is_regular_file(pngPath, ec) || !lb.contains(req.partId) || !tr.contains(req.partId)) {
          allPresent = false;
          break;
        }
        const auto& b = lb[req.partId];
        const PsdLayerRect resolved{
            b.value("x", req.manifestBounds.x),
            b.value("y", req.manifestBounds.y),
            b.value("w", req.manifestBounds.w),
            b.value("h", req.manifestBounds.h),
        };
        const auto& t = tr[req.partId];
        const PsdLayerRect texRect{
            t.value("x", resolved.x),
            t.value("y", resolved.y),
            t.value("w", resolved.w),
            t.value("h", resolved.h),
        };
        // If a part requires uncropped AlphaMap (allowAlphaCrop == false) but cache had a crop, rebuild.
        if (!req.allowAlphaCrop && !RectsEqual(texRect, resolved)) {
          allPresent = false;
          break;
        }
        outResult.partPngPaths[req.partId] = pngPath;
        outResult.resolvedBounds[req.partId] = resolved;
        outResult.textureRects[req.partId] = texRect;
        outResult.layerBlendKeys[req.partId] = bk.value(req.partId, std::string("norm"));
        if (!RectsEqual(texRect, resolved)) croppedCount++;
      }
      if (allPresent) {
        outResult.cacheHit = true;
        outResult.extractedCount = static_cast<uint32_t>(requests.size());
        outResult.croppedCount = croppedCount;
        return true;
      }
      outResult.partPngPaths.clear();
      outResult.resolvedBounds.clear();
      outResult.textureRects.clear();
      outResult.layerBlendKeys.clear();
    }
  }

  // 2. Cache miss or PSD updated: memory-map disk PSD or invoke archive provider
  MappedReadOnlyFile mappedPsd;
  std::vector<uint8_t> ownedPsdBytes;
  const uint8_t* rawPsdPtr = nullptr;
  size_t rawPsdSize = 0;
  if (loadPsdBytes && *loadPsdBytes) {
    if (!(*loadPsdBytes)(ownedPsdBytes, outError)) {
      return false;
    }
    if (ownedPsdBytes.size() < 26) {
      if (outError) *outError = "PSD_ARCHIVE_BUFFER_TOO_SMALL";
      return false;
    }
    rawPsdPtr = ownedPsdBytes.data();
    rawPsdSize = ownedPsdBytes.size();
  } else {
    if (!mappedPsd.Open(cacheKeyPath, outError)) {
      return false;
    }
    rawPsdPtr = mappedPsd.data();
    rawPsdSize = mappedPsd.size();
  }

  uint16_t depth = 8;
  bool isPsb = false;
  std::vector<ParsedPsdLayer> layers;
  if (!ParsePsdLayerIndex(rawPsdPtr, rawPsdSize, depth, isPsb, layers, outError)) {
    return false;
  }

  // Index non-divider layers by exact name (last wins if duplicate)
  std::unordered_map<std::string, size_t> layerByName;
  layerByName.reserve(layers.size());
  for (size_t i = 0; i < layers.size(); ++i) {
    if (layers[i].isGroupDivider || layers[i].name.empty()) continue;
    layerByName[layers[i].name] = i;
  }

  // Pre-validate all requested layers before spawning workers
  std::vector<size_t> reqLayerIdx(requests.size(), 0);
  for (size_t i = 0; i < requests.size(); ++i) {
    const auto& req = requests[i];
    const std::string lookupName = !req.layerName.empty() ? req.layerName : req.partId;
    auto it = layerByName.find(lookupName);
    if (it == layerByName.end() && lookupName != req.partId) {
      it = layerByName.find(req.partId);
    }
    if (it == layerByName.end()) {
      if (outError) *outError = "PSD_LAYER_NOT_FOUND:" + lookupName;
      return false;
    }
    reqLayerIdx[i] = it->second;
  }

  fs::create_directories(partsDir, ec);
  if (ec) {
    if (outError) *outError = "CACHE_DIR_CREATE_FAILED";
    return false;
  }

  // 3. Longest-Processing-Time-First (LPT) parallel layer decode & zero-copy WIC PNG write
  struct WorkOutput {
    fs::path pngPath;
    PsdLayerRect resolvedBounds;
    PsdLayerRect textureRect;
    bool cropped = false;
    bool ok = false;
  };
  std::vector<WorkOutput> outputs(requests.size());

  std::vector<size_t> workOrder(requests.size());
  std::iota(workOrder.begin(), workOrder.end(), 0);
  std::sort(workOrder.begin(), workOrder.end(), [&](size_t a, size_t b) {
    const auto& la = layers[reqLayerIdx[a]];
    const auto& lb = layers[reqLayerIdx[b]];
    return static_cast<uint64_t>(la.width) * la.height > static_cast<uint64_t>(lb.width) * lb.height;
  });

  const unsigned int hw = std::thread::hardware_concurrency();
  const size_t maxThreads = std::clamp<size_t>(hw == 0 ? 4u : hw, 2u, 8u);
  const size_t workerCount = std::min<size_t>(requests.size(), maxThreads);

  MemoryBudgetGate budgetGate(kMaxParallelUnpackInFlightBytes);
  std::atomic<size_t> nextWork{0};
  std::atomic<bool> failed{false};
  std::mutex errMutex;
  std::string firstError;

  auto setError = [&](std::string msg) {
    if (!failed.exchange(true)) {
      std::lock_guard<std::mutex> lock(errMutex);
      firstError = std::move(msg);
    }
  };

  auto workerFn = [&]() {
    const HRESULT coHr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = SUCCEEDED(coHr);
    struct CoGuard {
      bool active = false;
      ~CoGuard() {
        if (active) ::CoUninitialize();
      }
    } coGuard{needUninit};

    ComPtr<IWICImagingFactory> wicFactory;
    if (FAILED(::CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&wicFactory))) || !wicFactory) {
      setError("WIC_FACTORY_INIT_FAILED");
      return;
    }

    const uint8_t* psdPtr = rawPsdPtr;

    while (!failed.load(std::memory_order_acquire)) {
      const size_t wSlot = nextWork.fetch_add(1, std::memory_order_relaxed);
      if (wSlot >= workOrder.size()) break;

      const size_t reqIdx = workOrder[wSlot];
      const auto& req = requests[reqIdx];
      const auto& layer = layers[reqLayerIdx[reqIdx]];
      const std::string lookupName = !req.layerName.empty() ? req.layerName : req.partId;

      // Estimate working RAM: 4 channel planes + 1 BGRA output (~8 bytes/px, min 4 MB)
      const uint64_t layerPixels = static_cast<uint64_t>(layer.width) * layer.height;
      const uint64_t estWorkBytes = std::max<uint64_t>(4ull * 1024ull * 1024ull, layerPixels * 8ull);
      ScopedMemoryBudget budgetScope(budgetGate, estWorkBytes);

      std::vector<uint8_t> planeR, planeG, planeB, planeA;
      bool hasR = false, hasG = false, hasB = false, hasA = false;

      size_t chOff = layer.channelDataOffset;
      for (const auto& ch : layer.channels) {
        if (ch.id == 0 || ch.id == 1 || ch.id == 2 || ch.id == -1) {
          std::vector<uint8_t> decoded;
          if (!DecodePsdChannelPlane(
                  psdPtr + chOff,
                  static_cast<size_t>(ch.dataLen),
                  layer.width,
                  layer.height,
                  depth,
                  isPsb,
                  decoded)) {
            setError("PSD_DECODE_CHANNEL_FAILED:" + lookupName);
            return;
          }
          if (ch.id == 0) { planeR = std::move(decoded); hasR = true; }
          else if (ch.id == 1) { planeG = std::move(decoded); hasG = true; }
          else if (ch.id == 2) { planeB = std::move(decoded); hasB = true; }
          else if (ch.id == -1) { planeA = std::move(decoded); hasA = true; }
        }
        chOff += static_cast<size_t>(ch.dataLen);
      }

      // Logical union rect with manifestBounds so Photoshop transparent-border trimming
      // NEVER shifts UVs/head9Axis, while painting outside old bounds expands cleanly.
      const PsdLayerRect mb = req.manifestBounds;
      const bool hasManifestRect = (mb.w > 0 && mb.h > 0);
      int32_t ux0 = layer.left;
      int32_t uy0 = layer.top;
      int32_t ux1 = layer.right;
      int32_t uy1 = layer.bottom;
      if (hasManifestRect) {
        if (layer.width == 0 || layer.height == 0) {
          ux0 = mb.x;
          uy0 = mb.y;
          ux1 = mb.x + mb.w;
          uy1 = mb.y + mb.h;
        } else {
          ux0 = std::min(mb.x, layer.left);
          uy0 = std::min(mb.y, layer.top);
          ux1 = std::max(mb.x + mb.w, layer.right);
          uy1 = std::max(mb.y + mb.h, layer.bottom);
        }
      }
      const int32_t outW = std::max<int32_t>(1, ux1 - ux0);
      const int32_t outH = std::max<int32_t>(1, uy1 - uy0);
      const PsdLayerRect resolved{ux0, uy0, outW, outH};

      // Optional Tight Alpha Crop (zero visual drift: textureRects is tracked independently of resolvedBounds)
      PsdLayerRect texRect = resolved;
      bool didCrop = false;
      const uint64_t logicalPixels = static_cast<uint64_t>(outW) * static_cast<uint64_t>(outH);
      if (req.allowAlphaCrop && hasA && logicalPixels >= 128ull * 128ull) {
        uint32_t minLx = 0, minLy = 0, maxLx = 0, maxLy = 0;
        if (ComputeTightAlphaBounds(planeA, layer.width, layer.height, minLx, minLy, maxLx, maxLy)) {
          constexpr int32_t kCropPadPx = 2;
          const int32_t cx0 = std::max(ux0, layer.left + static_cast<int32_t>(minLx) - kCropPadPx);
          const int32_t cy0 = std::max(uy0, layer.top + static_cast<int32_t>(minLy) - kCropPadPx);
          const int32_t cx1 = std::min(ux1, layer.left + static_cast<int32_t>(maxLx) + 1 + kCropPadPx);
          const int32_t cy1 = std::min(uy1, layer.top + static_cast<int32_t>(maxLy) + 1 + kCropPadPx);
          const int32_t cw = std::max<int32_t>(1, cx1 - cx0);
          const int32_t ch = std::max<int32_t>(1, cy1 - cy0);
          const uint64_t croppedPixels = static_cast<uint64_t>(cw) * static_cast<uint64_t>(ch);
          // Only crop when it saves at least 20% pixels/VRAM (leaves tightly authored rigs untouched)
          if (croppedPixels * 100ull <= logicalPixels * 80ull) {
            texRect = PsdLayerRect{cx0, cy0, cw, ch};
            didCrop = true;
          }
        } else {
          // Completely empty transparent layer -> tiny 4x4 placeholder inside logical bounds
          texRect = PsdLayerRect{ux0, uy0, std::min<int32_t>(4, outW), std::min<int32_t>(4, outH)};
          didCrop = !RectsEqual(texRect, resolved);
        }
      }

      // Assemble straight-alpha BGRA directly for zero-copy WIC PNG write!
      const uint32_t tw = static_cast<uint32_t>(texRect.w);
      const uint32_t th = static_cast<uint32_t>(texRect.h);
      std::vector<uint8_t> bgra(static_cast<size_t>(tw) * th * 4, 0);
      if (layer.width > 0 && layer.height > 0) {
        const int32_t ix0 = std::max(layer.left, texRect.x);
        const int32_t iy0 = std::max(layer.top, texRect.y);
        const int32_t ix1 = std::min(layer.right, texRect.x + texRect.w);
        const int32_t iy1 = std::min(layer.bottom, texRect.y + texRect.h);
        if (ix1 > ix0 && iy1 > iy0) {
          const int32_t copyW = ix1 - ix0;
          const int32_t srcStartX = ix0 - layer.left;
          const int32_t dstStartX = ix0 - texRect.x;
          for (int32_t cy = iy0; cy < iy1; ++cy) {
            const size_t srcRow = static_cast<size_t>(cy - layer.top) * layer.width + static_cast<size_t>(srcStartX);
            const size_t dstRow = (static_cast<size_t>(cy - texRect.y) * tw + static_cast<size_t>(dstStartX)) * 4;
            uint8_t* dst = bgra.data() + dstRow;
            for (int32_t dx = 0; dx < copyW; ++dx) {
              const size_t si = srcRow + static_cast<size_t>(dx);
              const size_t di = static_cast<size_t>(dx) * 4;
              dst[di + 0] = hasB ? planeB[si] : 0;
              dst[di + 1] = hasG ? planeG[si] : 0;
              dst[di + 2] = hasR ? planeR[si] : 0;
              dst[di + 3] = hasA ? planeA[si] : 255;
            }
          }
        }
      }

      // Free channel planes BEFORE PNG compression to minimize peak per-worker memory!
      planeR.clear(); planeR.shrink_to_fit();
      planeG.clear(); planeG.shrink_to_fit();
      planeB.clear(); planeB.shrink_to_fit();
      planeA.clear(); planeA.shrink_to_fit();

      const fs::path pngPath = partsDir / fs::u8path(req.partId + ".png");
      if (!SavePixelBufferToPngWicWithFactory(
              wicFactory.Get(), bgra.data(), tw, th, tw * 4, /*isBgra=*/true, /*unpremultiply=*/false, pngPath)) {
        setError("CACHE_PNG_WRITE_FAILED:" + req.partId);
        return;
      }

      outputs[reqIdx] = WorkOutput{pngPath, resolved, texRect, didCrop, true};
    }
  };

  if (workerCount <= 1) {
    workerFn();
  } else {
    std::vector<std::thread> threads;
    threads.reserve(workerCount);
    for (size_t t = 0; t < workerCount; ++t) {
      threads.emplace_back(workerFn);
    }
    for (auto& th : threads) {
      if (th.joinable()) th.join();
    }
  }

  if (failed.load(std::memory_order_acquire)) {
    if (outError) *outError = firstError.empty() ? "PSD_UNPACK_FAILED" : firstError;
    return false;
  }

  json layerBoundsJson = json::object();
  json textureRectsJson = json::object();
  json layerBlendKeysJson = json::object();
  uint32_t extracted = 0;
  uint32_t croppedCount = 0;

  for (size_t i = 0; i < requests.size(); ++i) {
    if (!outputs[i].ok) {
      if (outError) *outError = "PSD_LAYER_INCOMPLETE:" + requests[i].partId;
      return false;
    }
    const auto& id = requests[i].partId;
    const auto& rb = outputs[i].resolvedBounds;
    const auto& tr = outputs[i].textureRect;
    const std::string& bkey = layers[reqLayerIdx[i]].blendKey;
    outResult.partPngPaths[id] = outputs[i].pngPath;
    outResult.resolvedBounds[id] = rb;
    outResult.textureRects[id] = tr;
    outResult.layerBlendKeys[id] = bkey;
    layerBoundsJson[id] = {{"x", rb.x}, {"y", rb.y}, {"w", rb.w}, {"h", rb.h}};
    textureRectsJson[id] = {{"x", tr.x}, {"y", tr.y}, {"w", tr.w}, {"h", tr.h}};
    layerBlendKeysJson[id] = bkey;
    extracted++;
    if (outputs[i].cropped) croppedCount++;
  }

  // Write cache_meta.json atomically at the end so partial unpacks never produce false hits
  const auto psdU8 = cacheKeyPath.u8string();
  json metaOut = {
      {"formatVersion", kPsdCacheFormatVersion},
      {"modelId", modelId},
      {"sourcePsd", std::string(psdU8.begin(), psdU8.end())},
      {"psdSize", psdSize},
      {"psdMtimeTicks", mtimeTicks},
      {"extractedCount", extracted},
      {"croppedCount", croppedCount},
      {"layerBounds", layerBoundsJson},
      {"textureRects", textureRectsJson},
      {"layerBlendKeys", layerBlendKeysJson},
  };
  {
    std::ofstream ofs(metaPath, std::ios::binary | std::ios::trunc);
    const std::string dump = metaOut.dump(2) + "\n";
    ofs.write(dump.data(), static_cast<std::streamsize>(dump.size()));
  }

  outResult.cacheHit = false;
  outResult.extractedCount = extracted;
  outResult.croppedCount = croppedCount;
  return true;
}

}  // namespace

bool EnsurePsdPartsCached(
    const std::string& modelId,
    const fs::path& psdPath,
    const std::vector<PsdPartRequest>& requests,
    bool forceRebuild,
    PsdCacheResult& outResult,
    std::string* outError) {
  std::error_code ec;
  if (!fs::is_regular_file(psdPath, ec)) {
    if (outError) *outError = "PSD_FILE_NOT_FOUND";
    return false;
  }
  const uint64_t psdSize = fs::file_size(psdPath, ec);
  if (ec || psdSize < 26) {
    if (outError) *outError = "PSD_FILE_STAT_FAILED";
    return false;
  }
  const auto ftime = fs::last_write_time(psdPath, ec);
  const int64_t mtimeTicks = ec ? 0 : ftime.time_since_epoch().count();
  return EnsurePsdPartsCachedImpl(
      modelId, psdPath, psdSize, mtimeTicks, nullptr, requests, forceRebuild, outResult, outError);
}

bool EnsurePsdPartsCachedFromProvider(
    const std::string& modelId,
    const fs::path& cacheKeyPath,
    uint64_t psdSize,
    int64_t mtimeTicks,
    const std::function<bool(std::vector<uint8_t>&, std::string*)>& loadPsdBytes,
    const std::vector<PsdPartRequest>& requests,
    bool forceRebuild,
    PsdCacheResult& outResult,
    std::string* outError) {
  return EnsurePsdPartsCachedImpl(
      modelId, cacheKeyPath, psdSize, mtimeTicks, &loadPsdBytes, requests, forceRebuild, outResult, outError);
}

}  // namespace qitide
