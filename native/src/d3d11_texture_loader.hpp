#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <filesystem>

namespace qitide {

struct LoadedTextureD3D11 {
  Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
  uint32_t width = 0;
  uint32_t height = 0;
};

/**
 * Decodes PNG/WebP/JPEG via Windows Imaging Component (WIC), converts straight alpha to
 * premultiplied 32-bit BGRA (`GUID_WICPixelFormat32bppPBGRA`), uploads to D3D11 with hardware
 * mipmaps, and returns the shader resource view ready for `CubismRenderer_D3D11::BindTexture`.
 */
bool LoadPremultipliedTextureD3D11(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const std::filesystem::path& filePath,
    LoadedTextureD3D11& outTexture);

}  // namespace qitide
