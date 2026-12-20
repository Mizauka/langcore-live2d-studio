#pragma once

#include <d3d11.h>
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

/**
 * Decodes PNG/WebP/JPEG via Windows Imaging Component (WIC), converts straight alpha to
 * premultiplied 32-bit RGBA (`GUID_WICPixelFormat32bppPRGBA`), uploads to D3D11 with hardware
 * mipmaps, and optionally extracts the 1-byte-per-pixel alpha channel for contour/lid/mouth analysis.
 */
bool LoadPremultipliedTextureD3D11(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const std::filesystem::path& filePath,
    LoadedTextureD3D11& outTexture,
    std::vector<uint8_t>* outAlphaMap = nullptr);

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
