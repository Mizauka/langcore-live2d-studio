#include "langrig_zip.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <fstream>

namespace langrig {

namespace {

namespace fs = std::filesystem;

inline uint16_t ReadU16LE(const uint8_t* p) {
  return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t ReadU32LE(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) |
         (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

inline uint64_t ReadU64LE(const uint8_t* p) {
  return static_cast<uint64_t>(ReadU32LE(p)) |
         (static_cast<uint64_t>(ReadU32LE(p + 4)) << 32);
}

struct BitReader {
  const uint8_t* data = nullptr;
  size_t size = 0;
  size_t bytePos = 0;
  uint32_t bitBuf = 0;
  int bitCount = 0;
  bool overflow = false;

  void EnsureBits(int n) {
    while (bitCount < n && bytePos < size) {
      bitBuf |= static_cast<uint32_t>(data[bytePos++]) << bitCount;
      bitCount += 8;
    }
  }

  uint32_t ReadBits(int n) {
    if (n <= 0) return 0;
    EnsureBits(n);
    if (bitCount < n) {
      overflow = true;
      return 0;
    }
    const uint32_t v = bitBuf & ((1u << n) - 1u);
    bitBuf >>= n;
    bitCount -= n;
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
      if (br.overflow) return -1;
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

std::string ToLowerAscii(std::string_view s) {
  std::string out(s);
  std::transform(out.begin(), out.end(), out.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return out;
}

}  // namespace

uint32_t ComputeCrc32(const uint8_t* data, size_t size) {
  static const std::array<uint32_t, 256> kTable = []() {
    std::array<uint32_t, 256> t{};
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (int k = 0; k < 8; ++k) {
        c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
      }
      t[i] = c;
    }
    return t;
  }();

  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < size; ++i) {
    crc = kTable[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
  }
  return crc ^ 0xFFFFFFFFu;
}

bool InflateRawDeflate(
    const uint8_t* src,
    size_t srcLen,
    size_t expectedOut,
    std::vector<uint8_t>& out,
    std::string* outError) {
  out.clear();
  if (!src && srcLen > 0) {
    if (outError) *outError = "DEFLATE_NULL_SRC";
    return false;
  }
  BitReader br{src, srcLen, 0, 0, 0, false};
  if (expectedOut > 0 && expectedOut <= 512ull * 1024ull * 1024ull) {
    out.reserve(expectedOut);
  }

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
    if (br.overflow) {
      if (outError) *outError = "DEFLATE_TRUNCATED_HEADER";
      return false;
    }

    if (btype == 0) {
      br.AlignToByte();
      const uint16_t len = static_cast<uint16_t>(br.ReadBits(16));
      const uint16_t nlen = static_cast<uint16_t>(br.ReadBits(16));
      if (br.overflow || static_cast<uint16_t>(~len) != nlen) {
        if (outError) *outError = "DEFLATE_INVALID_STORED_BLOCK";
        return false;
      }
      if (br.bytePos + len > br.size) {
        if (outError) *outError = "DEFLATE_STORED_TRUNCATED";
        return false;
      }
      const size_t oldSz = out.size();
      out.resize(oldSz + len);
      if (len > 0) {
        std::memcpy(out.data() + oldSz, br.data + br.bytePos, len);
        br.bytePos += len;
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
        if (br.overflow || hlit > 286 || hdist > 30) {
          if (outError) *outError = "DEFLATE_INVALID_DYNAMIC_HEADER";
          return false;
        }
        uint8_t codeLens[19] = {};
        for (int i = 0; i < hclen; ++i) {
          codeLens[kCodeLenOrder[i]] = static_cast<uint8_t>(br.ReadBits(3));
        }
        HuffTable codeTable;
        if (!codeTable.Build(codeLens, 19)) {
          if (outError) *outError = "DEFLATE_BAD_CODELEN_TABLE";
          return false;
        }
        std::vector<uint8_t> allLens(static_cast<size_t>(hlit + hdist), 0);
        int idx = 0;
        while (idx < hlit + hdist) {
          const int sym = codeTable.Decode(br);
          if (sym < 0) {
            if (outError) *outError = "DEFLATE_BAD_CODELEN_SYM";
            return false;
          }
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
            if (br.overflow) return false;
            for (int r = 0; r < repeat && idx < hlit + hdist; ++r) {
              allLens[static_cast<size_t>(idx++)] = val;
            }
          }
        }
        if (!litTable.Build(allLens.data(), hlit) || !distTable.Build(allLens.data() + hlit, hdist)) {
          if (outError) *outError = "DEFLATE_BAD_DYNAMIC_TABLES";
          return false;
        }
      }

      while (true) {
        const int sym = litTable.Decode(br);
        if (sym < 0) {
          if (outError) *outError = "DEFLATE_BAD_LIT_SYM";
          return false;
        }
        if (sym < 256) {
          out.push_back(static_cast<uint8_t>(sym));
        } else if (sym == 256) {
          break;
        } else {
          const int lenIdx = sym - 257;
          if (lenIdx < 0 || lenIdx >= 29) return false;
          const int length = kLenBase[lenIdx] + static_cast<int>(br.ReadBits(kLenExtra[lenIdx]));
          const int distSym = distTable.Decode(br);
          if (distSym < 0 || distSym >= 30 || br.overflow) return false;
          const size_t dist = static_cast<size_t>(kDistBase[distSym]) + br.ReadBits(kDistExtra[distSym]);
          if (br.overflow || dist == 0 || dist > out.size()) {
            if (outError) *outError = "DEFLATE_INVALID_DISTANCE";
            return false;
          }
          for (int k = 0; k < length; ++k) {
            out.push_back(out[out.size() - dist]);
          }
        }
      }
    } else {
      if (outError) *outError = "DEFLATE_INVALID_BTYPE";
      return false;
    }
  } while (!bfinal);

  return true;
}

std::string ZipArchive::NormalizeSafeRelPath(std::string_view raw) {
  if (raw.empty()) return {};
  std::string s;
  s.reserve(raw.size());
  for (char c : raw) {
    if (c == '\\') return {};  // Reject Windows backslashes in canonical package paths
    if (c == '\0') return {};
    s.push_back(c);
  }
  while (!s.empty() && s.front() == '.') {
    if (s.size() >= 2 && s[1] == '/') {
      s.erase(0, 2);
    } else {
      break;
    }
  }
  if (s.empty() || s.front() == '/') return {};
  if (s.size() >= 2 && std::isalpha(static_cast<unsigned char>(s[0])) && s[1] == ':') return {};

  // Split by '/' and reject empty segments (except trailing dir slash), ".", and ".."
  std::string out;
  size_t pos = 0;
  while (pos < s.size()) {
    size_t slash = s.find('/', pos);
    const bool isLast = (slash == std::string::npos);
    const std::string seg = isLast ? s.substr(pos) : s.substr(pos, slash - pos);
    if (seg.empty()) {
      if (isLast) break;  // Ignore trailing directory slash
      return {};
    }
    if (seg == "." || seg == "..") return {};
    if (!out.empty()) out.push_back('/');
    out.append(seg);
    if (isLast) break;
    pos = slash + 1;
  }
  return out;
}

bool ZipArchive::FileStartsWithZipMagic(const fs::path& filePath) {
  std::ifstream ifs(filePath, std::ios::binary);
  if (!ifs) return false;
  uint8_t hdr[4] = {};
  ifs.read(reinterpret_cast<char*>(hdr), 4);
  if (ifs.gcount() < 4) return false;
  return hdr[0] == 'P' && hdr[1] == 'K' &&
         ((hdr[2] == 3 && hdr[3] == 4) || (hdr[2] == 5 && hdr[3] == 6));
}

void ZipArchive::Close() {
  buffer_.clear();
  buffer_.shrink_to_fit();
  entries_.clear();
  entryIndexByPath_.clear();
}

bool ZipArchive::OpenFile(const fs::path& zipPath, std::string* outError) {
  Close();
  std::ifstream ifs(zipPath, std::ios::binary | std::ios::ate);
  if (!ifs) {
    if (outError) *outError = "ZIP_OPEN_FAILED";
    return false;
  }
  const auto sz = ifs.tellg();
  if (sz < 22) {
    if (outError) *outError = "ZIP_TOO_SMALL";
    return false;
  }
  buffer_.resize(static_cast<size_t>(sz));
  ifs.seekg(0, std::ios::beg);
  ifs.read(reinterpret_cast<char*>(buffer_.data()), sz);
  if (!ifs) {
    Close();
    if (outError) *outError = "ZIP_READ_FAILED";
    return false;
  }
  return ParseCentralDirectory(outError);
}

bool ZipArchive::OpenMemory(const uint8_t* data, size_t size, std::string* outError) {
  Close();
  if (!data || size < 22) {
    if (outError) *outError = "ZIP_TOO_SMALL";
    return false;
  }
  buffer_.assign(data, data + size);
  return ParseCentralDirectory(outError);
}

bool ZipArchive::ParseCentralDirectory(std::string* outError) {
  const size_t n = buffer_.size();
  const uint8_t* d = buffer_.data();

  // Locate End of Central Directory (EOCD: 0x06054b50) scanning backward up to 64 KiB + 22 bytes
  const size_t minOff = (n > 65557) ? (n - 65557) : 0;
  size_t eocdOff = std::string::npos;
  for (size_t i = n - 22;; --i) {
    if (ReadU32LE(d + i) == 0x06054b50u) {
      const uint16_t commentLen = ReadU16LE(d + i + 20);
      if (i + 22 + commentLen == n) {
        eocdOff = i;
        break;
      }
    }
    if (i == minOff) break;
  }
  if (eocdOff == std::string::npos) {
    if (outError) *outError = "ZIP_EOCD_NOT_FOUND";
    return false;
  }

  uint64_t totalEntries = ReadU16LE(d + eocdOff + 10);
  uint64_t cdSize = ReadU32LE(d + eocdOff + 12);
  uint64_t cdOffset = ReadU32LE(d + eocdOff + 16);

  // Optional ZIP64 EOCD Locator (0x07064b50) 20 bytes before EOCD
  if (eocdOff >= 20 && ReadU32LE(d + eocdOff - 20) == 0x07064b50u) {
    const uint64_t z64EocdOff = ReadU64LE(d + eocdOff - 12);
    if (z64EocdOff + 56 <= n && ReadU32LE(d + z64EocdOff) == 0x06064b50u) {
      totalEntries = ReadU64LE(d + z64EocdOff + 32);
      cdSize = ReadU64LE(d + z64EocdOff + 40);
      cdOffset = ReadU64LE(d + z64EocdOff + 48);
    }
  }

  if (cdOffset > n || cdSize > n - cdOffset) {
    if (outError) *outError = "ZIP_CD_OUT_OF_BOUNDS";
    return false;
  }

  size_t pos = static_cast<size_t>(cdOffset);
  const size_t cdEnd = static_cast<size_t>(cdOffset + cdSize);
  entries_.reserve(static_cast<size_t>(std::min<uint64_t>(totalEntries, 65536ull)));

  for (uint64_t idx = 0; idx < totalEntries && pos + 46 <= cdEnd; ++idx) {
    if (ReadU32LE(d + pos) != 0x02014b50u) {
      if (outError) *outError = "ZIP_BAD_CD_SIGNATURE";
      return false;
    }
    const uint16_t method = ReadU16LE(d + pos + 10);
    const uint32_t crc = ReadU32LE(d + pos + 16);
    uint64_t compSz = ReadU32LE(d + pos + 20);
    uint64_t uncompSz = ReadU32LE(d + pos + 24);
    const uint16_t nameLen = ReadU16LE(d + pos + 28);
    const uint16_t extraLen = ReadU16LE(d + pos + 30);
    const uint16_t commentLen = ReadU16LE(d + pos + 32);
    uint64_t localOff = ReadU32LE(d + pos + 42);

    if (pos + 46 + nameLen + extraLen + commentLen > cdEnd) {
      if (outError) *outError = "ZIP_CD_ENTRY_TRUNCATED";
      return false;
    }

    std::string rawName(reinterpret_cast<const char*>(d + pos + 46), nameLen);
    // Check ZIP64 extra field (header ID 0x0001) if any field is 0xFFFFFFFF
    size_t exPos = pos + 46 + nameLen;
    const size_t exEnd = exPos + extraLen;
    while (exPos + 4 <= exEnd) {
      const uint16_t tag = ReadU16LE(d + exPos);
      const uint16_t sz = ReadU16LE(d + exPos + 2);
      exPos += 4;
      if (exPos + sz > exEnd) break;
      if (tag == 0x0001u) {
        size_t p64 = exPos;
        if (uncompSz == 0xFFFFFFFFu && p64 + 8 <= exPos + sz) {
          uncompSz = ReadU64LE(d + p64);
          p64 += 8;
        }
        if (compSz == 0xFFFFFFFFu && p64 + 8 <= exPos + sz) {
          compSz = ReadU64LE(d + p64);
          p64 += 8;
        }
        if (localOff == 0xFFFFFFFFu && p64 + 8 <= exPos + sz) {
          localOff = ReadU64LE(d + p64);
          p64 += 8;
        }
      }
      exPos += sz;
    }

    pos += 46 + nameLen + extraLen + commentLen;

    // Skip directory entries
    if (!rawName.empty() && rawName.back() == '/') continue;

    // Convert backslashes to slashes before safe normalization only if safe?
    // Spec forbids traversal; reject unsafe paths cleanly.
    const std::string norm = NormalizeSafeRelPath(rawName);
    if (norm.empty()) continue;

    ZipEntryInfo info;
    info.name = norm;
    info.compressionMethod = method;
    info.crc32 = crc;
    info.compressedSize = compSz;
    info.uncompressedSize = uncompSz;
    info.localHeaderOffset = localOff;
    entryIndexByPath_[norm] = entries_.size();
    entries_.push_back(std::move(info));
  }

  return true;
}

bool ZipArchive::HasEntry(std::string_view relPath) const {
  return FindEntry(relPath) != nullptr;
}

const ZipEntryInfo* ZipArchive::FindEntry(std::string_view relPath) const {
  const std::string norm = NormalizeSafeRelPath(relPath);
  if (norm.empty()) return nullptr;
  auto it = entryIndexByPath_.find(norm);
  if (it == entryIndexByPath_.end()) return nullptr;
  return &entries_[it->second];
}

std::vector<std::string> ZipArchive::ListEntries(std::string_view prefix) const {
  std::string normPrefix;
  if (!prefix.empty()) {
    normPrefix = NormalizeSafeRelPath(prefix);
    if (!normPrefix.empty() && normPrefix.back() != '/') normPrefix.push_back('/');
  }
  std::vector<std::string> out;
  for (const auto& e : entries_) {
    if (normPrefix.empty() || e.name.rfind(normPrefix, 0) == 0) {
      out.push_back(e.name);
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

bool ZipArchive::ReadEntryBytes(
    std::string_view relPath,
    std::vector<uint8_t>& outBytes,
    std::string* outError) const {
  outBytes.clear();
  const ZipEntryInfo* e = FindEntry(relPath);
  if (!e) {
    if (outError) *outError = "ZIP_ENTRY_NOT_FOUND:" + std::string(relPath);
    return false;
  }
  const size_t n = buffer_.size();
  const uint8_t* d = buffer_.data();
  if (e->localHeaderOffset + 30 > n || ReadU32LE(d + e->localHeaderOffset) != 0x04034b50u) {
    if (outError) *outError = "ZIP_BAD_LOCAL_HEADER";
    return false;
  }
  const uint16_t lfNameLen = ReadU16LE(d + e->localHeaderOffset + 26);
  const uint16_t lfExtraLen = ReadU16LE(d + e->localHeaderOffset + 28);
  const uint64_t dataOff = e->localHeaderOffset + 30 + lfNameLen + lfExtraLen;
  if (dataOff > n || e->compressedSize > n - dataOff) {
    if (outError) *outError = "ZIP_DATA_OUT_OF_BOUNDS";
    return false;
  }

  const uint8_t* payload = d + dataOff;
  if (e->compressionMethod == 0) {
    outBytes.assign(payload, payload + e->compressedSize);
  } else if (e->compressionMethod == 8) {
    if (!InflateRawDeflate(
            payload,
            static_cast<size_t>(e->compressedSize),
            static_cast<size_t>(e->uncompressedSize),
            outBytes,
            outError)) {
      return false;
    }
  } else {
    if (outError) *outError = "ZIP_UNSUPPORTED_METHOD:" + std::to_string(e->compressionMethod);
    return false;
  }

  if (outBytes.size() != e->uncompressedSize) {
    if (outError) *outError = "ZIP_SIZE_MISMATCH";
    return false;
  }
  if (e->crc32 != 0 && ComputeCrc32(outBytes.data(), outBytes.size()) != e->crc32) {
    if (outError) *outError = "ZIP_CRC32_MISMATCH";
    return false;
  }
  return true;
}

bool ZipArchive::ReadEntryText(
    std::string_view relPath,
    std::string& outText,
    std::string* outError) const {
  std::vector<uint8_t> bytes;
  if (!ReadEntryBytes(relPath, bytes, outError)) return false;
  outText.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  return true;
}

// ---------------------------------------------------------------------------
// PackageFs (Isomorphic .l2rig ZIP Archive or Directory Reader)
// ---------------------------------------------------------------------------

bool PackageFs::IsLangRigV2Path(const fs::path& path) {
  std::error_code ec;
  if (fs::is_directory(path, ec)) {
    return fs::is_regular_file(path / L"manifest.json", ec);
  }
  if (!fs::is_regular_file(path, ec)) return false;

  const auto fnameU8 = path.filename().u8string();
  const std::string fnameLower = ToLowerAscii(std::string(fnameU8.begin(), fnameU8.end()));
  if (fnameLower == "manifest.json") {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;
    nlohmann::json j = nlohmann::json::parse(ifs, nullptr, false);
    return !j.is_discarded() && j.is_object() && j.value("schema", "") == "langrig/2.0";
  }
  if (fnameLower.size() > 6 && fnameLower.substr(fnameLower.size() - 6) == ".l2rig") {
    return true;
  }
  return ZipArchive::FileStartsWithZipMagic(path);
}

void PackageFs::Close() {
  open_ = false;
  isArchive_ = false;
  rootPath_.clear();
  archiveFileSize_ = 0;
  archiveMtimeTicks_ = 0;
  zip_.Close();
}

bool PackageFs::Open(const fs::path& packagePath, std::string* outError) {
  Close();
  std::error_code ec;
  if (fs::is_directory(packagePath, ec)) {
    if (!fs::is_regular_file(packagePath / L"manifest.json", ec)) {
      if (outError) *outError = "V2_MANIFEST_NOT_FOUND_IN_DIR";
      return false;
    }
    rootPath_ = fs::weakly_canonical(packagePath, ec);
    if (ec) rootPath_ = packagePath;
    isArchive_ = false;
    open_ = true;
    return true;
  }

  if (!fs::is_regular_file(packagePath, ec)) {
    if (outError) *outError = "PACKAGE_PATH_NOT_FOUND";
    return false;
  }

  const auto fnameU8 = packagePath.filename().u8string();
  const std::string fnameLower = ToLowerAscii(std::string(fnameU8.begin(), fnameU8.end()));
  if (fnameLower == "manifest.json") {
    const fs::path dir = packagePath.parent_path();
    rootPath_ = fs::weakly_canonical(dir, ec);
    if (ec) rootPath_ = dir;
    isArchive_ = false;
    open_ = true;
    return true;
  }

  if (!zip_.OpenFile(packagePath, outError)) {
    return false;
  }
  if (!zip_.HasEntry("manifest.json")) {
    zip_.Close();
    if (outError) *outError = "V2_MANIFEST_NOT_FOUND_IN_ARCHIVE";
    return false;
  }
  rootPath_ = fs::weakly_canonical(packagePath, ec);
  if (ec) rootPath_ = packagePath;
  archiveFileSize_ = fs::file_size(packagePath, ec);
  const auto ftime = fs::last_write_time(packagePath, ec);
  archiveMtimeTicks_ = ec ? 0 : ftime.time_since_epoch().count();
  isArchive_ = true;
  open_ = true;
  return true;
}

fs::path PackageFs::ResolveDiskPath(std::string_view relPath) const {
  if (!open_ || isArchive_) return {};
  const std::string norm = ZipArchive::NormalizeSafeRelPath(relPath);
  if (norm.empty()) return {};
  return rootPath_ / fs::u8path(norm);
}

bool PackageFs::Exists(std::string_view relPath) const {
  if (!open_) return false;
  const std::string norm = ZipArchive::NormalizeSafeRelPath(relPath);
  if (norm.empty()) return false;
  if (isArchive_) return zip_.HasEntry(norm);
  std::error_code ec;
  return fs::is_regular_file(rootPath_ / fs::u8path(norm), ec);
}

std::vector<std::string> PackageFs::ListEntries(std::string_view prefix) const {
  if (!open_) return {};
  if (isArchive_) return zip_.ListEntries(prefix);
  std::vector<std::string> out;
  std::string normPrefix;
  if (!prefix.empty()) {
    normPrefix = ZipArchive::NormalizeSafeRelPath(prefix);
    if (!normPrefix.empty() && normPrefix.back() != '/') normPrefix.push_back('/');
  }
  std::error_code ec;
  for (const auto& entry : fs::recursive_directory_iterator(rootPath_, ec)) {
    if (!entry.is_regular_file(ec)) continue;
    const auto rel = fs::relative(entry.path(), rootPath_, ec);
    if (ec) continue;
    const auto u8 = rel.generic_u8string();
    std::string s(u8.begin(), u8.end());
    const std::string norm = ZipArchive::NormalizeSafeRelPath(s);
    if (norm.empty()) continue;
    if (normPrefix.empty() || norm.rfind(normPrefix, 0) == 0) {
      out.push_back(norm);
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

bool PackageFs::ReadBytes(
    std::string_view relPath,
    std::vector<uint8_t>& outBytes,
    std::string* outError) const {
  outBytes.clear();
  if (!open_) {
    if (outError) *outError = "PACKAGE_NOT_OPEN";
    return false;
  }
  const std::string norm = ZipArchive::NormalizeSafeRelPath(relPath);
  if (norm.empty()) {
    if (outError) *outError = "INVALID_REL_PATH";
    return false;
  }
  if (isArchive_) {
    return zip_.ReadEntryBytes(norm, outBytes, outError);
  }
  const fs::path p = rootPath_ / fs::u8path(norm);
  std::ifstream ifs(p, std::ios::binary | std::ios::ate);
  if (!ifs) {
    if (outError) *outError = "PACKAGE_FILE_NOT_FOUND:" + norm;
    return false;
  }
  const auto sz = ifs.tellg();
  if (sz < 0) {
    if (outError) *outError = "PACKAGE_FILE_STAT_FAILED";
    return false;
  }
  outBytes.resize(static_cast<size_t>(sz));
  ifs.seekg(0, std::ios::beg);
  if (sz > 0) {
    ifs.read(reinterpret_cast<char*>(outBytes.data()), sz);
    if (!ifs) {
      outBytes.clear();
      if (outError) *outError = "PACKAGE_FILE_READ_FAILED";
      return false;
    }
  }
  return true;
}

bool PackageFs::ReadText(
    std::string_view relPath,
    std::string& outText,
    std::string* outError) const {
  std::vector<uint8_t> bytes;
  if (!ReadBytes(relPath, bytes, outError)) return false;
  outText.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  return true;
}

bool PackageFs::ReadJson(
    std::string_view relPath,
    nlohmann::json& outJson,
    std::string* outError) const {
  std::string text;
  if (!ReadText(relPath, text, outError)) return false;
  outJson = nlohmann::json::parse(text, nullptr, false);
  if (outJson.is_discarded()) {
    if (outError) *outError = "PACKAGE_JSON_PARSE_ERROR:" + std::string(relPath);
    return false;
  }
  return true;
}

bool PackageFs::GetEntryFingerprint(
    std::string_view relPath,
    fs::path& outCacheKeyPath,
    uint64_t& outSize,
    int64_t& outMtimeTicks) const {
  if (!open_) return false;
  const std::string norm = ZipArchive::NormalizeSafeRelPath(relPath);
  if (norm.empty()) return false;
  if (isArchive_) {
    const ZipEntryInfo* e = zip_.FindEntry(norm);
    if (!e) return false;
    outCacheKeyPath = rootPath_ / fs::u8path(norm);
    outSize = e->uncompressedSize;
    outMtimeTicks = archiveMtimeTicks_;
    return true;
  }
  const fs::path p = rootPath_ / fs::u8path(norm);
  std::error_code ec;
  if (!fs::is_regular_file(p, ec)) return false;
  outCacheKeyPath = p;
  outSize = fs::file_size(p, ec);
  const auto ft = fs::last_write_time(p, ec);
  outMtimeTicks = ec ? 0 : ft.time_since_epoch().count();
  return !ec;
}

}  // namespace langrig
