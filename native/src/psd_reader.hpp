#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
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
  // When true, layers with >= 20% transparent border waste are tight-alpha-cropped
  // into `textureRects` while keeping `resolvedBounds` unchanged for 100% UV/head9Axis parity.
  // Disabled automatically for CPU alpha-map parts (face_base, eye_sclera, mouth_cavity/closed/pout).
  bool allowAlphaCrop = true;
};

struct PsdCacheResult {
  std::filesystem::path cacheDir;
  bool cacheHit = false;
  uint32_t extractedCount = 0;
  uint32_t croppedCount = 0;
  // Resolved per-part cached PNG path (straight RGBA PNG in app cache)
  std::unordered_map<std::string, std::filesystem::path> partPngPaths;
  // Resolved logical per-part bounds (matches manifestBounds when unchanged or Photoshop-trimmed,
  // expands to union rect if artist painted outside old bounds)
  std::unordered_map<std::string, PsdLayerRect> resolvedBounds;
  // Actual canvas rect covered by the cached PNG (equals resolvedBounds unless tight-alpha-cropped)
  std::unordered_map<std::string, PsdLayerRect> textureRects;
  // Original Photoshop 4-byte ASCII blend mode key per layer (e.g. "norm", "mul ", "lddg", "over")
  std::unordered_map<std::string, std::string> layerBlendKeys;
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
 * - Uses Win32 memory-mapped I/O (`CreateFileMapping`/`MapViewOfFile`) for zero heap file copy.
 * - Extracts and WIC-encodes layers in parallel across worker threads under a bounded RAM budget.
 * - Automatically tight-alpha-crops padded/uncropped layers (zero-drift via separate `textureRects`).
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

/**
 * Memory/Archive-backed variant of EnsurePsdPartsCached (for `.l2rig` ZIP packages).
 * Checks the disk cache FIRST using (cacheKeyPath, psdSize, mtimeTicks); only invokes
 * `loadPsdBytes` on a cache miss so repeated loads of a `.l2rig` archive incur zero ZIP inflate!
 */
bool EnsurePsdPartsCachedFromProvider(
    const std::string& modelId,
    const std::filesystem::path& cacheKeyPath,
    uint64_t psdSize,
    int64_t mtimeTicks,
    const std::function<bool(std::vector<uint8_t>&, std::string*)>& loadPsdBytes,
    const std::vector<PsdPartRequest>& requests,
    bool forceRebuild,
    PsdCacheResult& outResult,
    std::string* outError = nullptr);

}  // namespace qitide
