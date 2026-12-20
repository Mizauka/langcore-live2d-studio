#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace qitide {

struct PsdLayerRect {
  int32_t x = 0;
  int32_t y = 0;
  int32_t w = 0;
  int32_t h = 0;
};

struct PsdPartRequest {
  std::string partId;
  std::string layerName;
  PsdLayerRect manifestBounds;
};

struct PsdCacheResult {
  std::filesystem::path cacheDir;
  bool cacheHit = false;
  uint32_t extractedCount = 0;
  // Resolved per-part cached PNG path (straight RGBA PNG in app cache)
  std::unordered_map<std::string, std::filesystem::path> partPngPaths;
  // Resolved per-part bounds (matches manifestBounds when unchanged or Photoshop-trimmed,
  // expands to union rect if artist painted outside old bounds)
  std::unordered_map<std::string, PsdLayerRect> resolvedBounds;
};

/**
 * Returns the persistent application-level parts cache root:
 *   %LOCALAPPDATA%\QiTideLangRigStudio\cache\parts
 * (or LANGRIG_CACHE_DIR env override when set).
 */
std::filesystem::path GetAppPartsCacheRoot();

/**
 * Computes the deterministic cache directory for a given (modelId, psdPath).
 */
std::filesystem::path ResolveModelPartsCacheDir(
    const std::string& modelId,
    const std::filesystem::path& psdPath);

/**
 * Extracts requested layers from a Photoshop PSD/PSB source file into the
 * persistent application cache directory (`cacheDir/parts/<partId>.png`).
 *
 * - On cache hit (matching PSD size, mtime, formatVersion, and all PNGs present),
 *   returns immediately without re-parsing the PSD.
 * - Supports PSD v1 & PSB v2, 8-bit & 16-bit RGB/RGBA, Raw (0), PackBits RLE (1),
 *   ZIP (2), ZIP+Predict (3), Unicode `luni` layer names, and nested folders.
 */
bool EnsurePsdPartsCached(
    const std::string& modelId,
    const std::filesystem::path& psdPath,
    const std::vector<PsdPartRequest>& requests,
    bool forceRebuild,
    PsdCacheResult& outResult,
    std::string* outError = nullptr);

}  // namespace qitide
