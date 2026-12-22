#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

namespace langrig {

// Pure C++20 IEEE 802.3 CRC-32 and RFC 1951 raw DEFLATE decompression (zero external libs).
uint32_t ComputeCrc32(const uint8_t* data, size_t size);
bool InflateRawDeflate(
    const uint8_t* src,
    size_t srcLen,
    size_t expectedOut,
    std::vector<uint8_t>& out,
    std::string* outError = nullptr);

struct ZipEntryInfo {
  std::string name;
  uint16_t compressionMethod = 0;  // 0 = STORE, 8 = DEFLATE
  uint32_t crc32 = 0;
  uint64_t compressedSize = 0;
  uint64_t uncompressedSize = 0;
  uint64_t localHeaderOffset = 0;
};

// Lightweight read-only PKZIP reader (STORE + DEFLATE, ZIP32 & ZIP64, path-traversal safe).
class ZipArchive {
 public:
  ZipArchive() = default;
  ~ZipArchive() = default;

  bool OpenFile(const std::filesystem::path& zipPath, std::string* outError = nullptr);
  bool OpenMemory(const uint8_t* data, size_t size, std::string* outError = nullptr);
  void Close();

  bool IsOpen() const { return !entries_.empty() || !buffer_.empty(); }
  bool HasEntry(std::string_view relPath) const;
  const ZipEntryInfo* FindEntry(std::string_view relPath) const;
  std::vector<std::string> ListEntries(std::string_view prefix = "") const;

  bool ReadEntryBytes(
      std::string_view relPath,
      std::vector<uint8_t>& outBytes,
      std::string* outError = nullptr) const;
  bool ReadEntryText(
      std::string_view relPath,
      std::string& outText,
      std::string* outError = nullptr) const;

  // Validates and normalizes an internal ZIP/package relative path.
  // Returns empty string if path contains traversal (".."), leading slash, drive letter, or backslash.
  static std::string NormalizeSafeRelPath(std::string_view raw);

  // Checks PKZIP magic bytes ("PK\x03\x04" or "PK\x05\x06") on disk without loading the file.
  static bool FileStartsWithZipMagic(const std::filesystem::path& filePath);

 private:
  bool ParseCentralDirectory(std::string* outError);

  std::vector<uint8_t> buffer_;
  std::vector<ZipEntryInfo> entries_;
  std::unordered_map<std::string, size_t> entryIndexByPath_;
};

// Isomorphic LangRig v2 Package Reader:
// Opens EITHER a single-file `.l2rig` ZIP archive OR an unpacked v2 directory (or its `manifest.json`).
class PackageFs {
 public:
  PackageFs() = default;
  ~PackageFs() = default;

  // Detects whether `path` is a LangRig v2 package (`.l2rig` ZIP, v2 directory, or v2 `manifest.json`).
  static bool IsLangRigV2Path(const std::filesystem::path& path);

  bool Open(const std::filesystem::path& packagePath, std::string* outError = nullptr);
  void Close();

  bool IsOpen() const { return open_; }
  bool IsArchive() const { return isArchive_; }
  const std::filesystem::path& RootPath() const { return rootPath_; }

  bool Exists(std::string_view relPath) const;
  std::vector<std::string> ListEntries(std::string_view prefix = "") const;

  bool ReadBytes(
      std::string_view relPath,
      std::vector<uint8_t>& outBytes,
      std::string* outError = nullptr) const;
  bool ReadText(
      std::string_view relPath,
      std::string& outText,
      std::string* outError = nullptr) const;
  bool ReadJson(
      std::string_view relPath,
      nlohmann::json& outJson,
      std::string* outError = nullptr) const;

  // Returns an OS path if unpacked on disk (empty for ZIP archive entries).
  std::filesystem::path ResolveDiskPath(std::string_view relPath) const;

  // Returns cache fingerprint (byte size + last write time ticks) for PSD caching.
  bool GetEntryFingerprint(
      std::string_view relPath,
      std::filesystem::path& outCacheKeyPath,
      uint64_t& outSize,
      int64_t& outMtimeTicks) const;

 private:
  bool open_ = false;
  bool isArchive_ = false;
  std::filesystem::path rootPath_;
  uint64_t archiveFileSize_ = 0;
  int64_t archiveMtimeTicks_ = 0;
  ZipArchive zip_;
};

}  // namespace langrig
