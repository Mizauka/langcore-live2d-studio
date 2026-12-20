#pragma once

#include <d3d11.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstdint>
#include <filesystem>
#include <vector>

namespace qitide {

struct LoadedTextureD3D11 {
  Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
  uint32_t width = 0;
  uint32_t height = 0;
};

struct DecodedPremulImage {
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t srcWidth = 0;
  uint32_t srcHeight = 0;
  std::vector<uint8_t> pixels;    // Premultiplied 32-bit RGBA (width * height * 4)
  std::vector<uint8_t> alphaMap;  // Optional 1-byte-per-pixel alpha map (width * height)
};

/**
 * Decodes PNG/WebP/JPEG via Windows Imaging Component (WIC) on CPU into premultiplied 32-bit RGBA.
 * Thread-safe when each worker passes its own COM-initialized IWICImagingFactory*.
 * If `maxTextureSize > 0` and either image edge exceeds it, downscales cleanly via high-quality
 * cubic WIC scaler in straight alpha BEFORE premultiplying (prevents dark border halos).
 */
bool DecodePremultipliedImageWic(
    IWICImagingFactory* factory,
    const std::filesystem::path& filePath,
    uint32_t maxTextureSize,
    bool extractAlphaMap,
    DecodedPremulImage& outImage);

/**
 * Uploads an already-decoded premultiplied RGBA image into a D3D11 RGBA8 texture with hardware
 * mipmaps. Must be called on the D3D11 immediate-context thread.
 */
bool UploadPremultipliedTextureD3D11(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const DecodedPremulImage& image,
    LoadedTextureD3D11& outTexture);

/**
 * Convenience wrapper: decodes + uploads a single texture via WIC -> D3D11.
 */
bool LoadPremultipliedTextureD3D11(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const std::filesystem::path& filePath,
    LoadedTextureD3D11& outTexture,
    std::vector<uint8_t>* outAlphaMap = nullptr,
    uint32_t maxTextureSize = 0,
    IWICImagingFactory* reusableFactory = nullptr);

/**
 * Encodes an 8-bit RGBA or BGRA pixel buffer to a lossless PNG file via WIC using an optional
 * caller-owned IWICImagingFactory* (avoids per-layer CoCreateInstance overhead in batch loops).
 * When `isBgra == true && unpremultiply == false && stride == width * 4`, encodes zero-copy
 * directly from `pixels` without allocating an intermediate BGRA staging vector.
 */
bool SavePixelBufferToPngWicWithFactory(
    IWICImagingFactory* reusableFactory,
    const uint8_t* pixels,
    uint32_t width,
    uint32_t height,
    uint32_t stride,
    bool isBgra,
    bool unpremultiply,
    const std::filesystem::path& outPath);

/**
 * Encodes an 8-bit RGBA or BGRA pixel buffer to a lossless PNG file via Windows Imaging Component (WIC).
 * When `unpremultiply` is true, converts premultiplied color channels back to straight alpha cleanly.
 */
bool SavePixelBufferToPngWic(
    const uint8_t* pixels,
    uint32_t width,
    uint32_t height,
    uint32_t stride,
    bool isBgra,
    bool unpremultiply,
    const std::filesystem::path& outPath);

/**
 * Encodes an 8-bit RGBA or BGRA pixel buffer to lossless PNG bytes in memory via WIC (zero disk I/O).
 */
bool EncodePixelBufferToPngWic(
    const uint8_t* pixels,
    uint32_t width,
    uint32_t height,
    uint32_t stride,
    bool isBgra,
    bool unpremultiply,
    std::vector<uint8_t>& outPng);

}  // namespace qitide
