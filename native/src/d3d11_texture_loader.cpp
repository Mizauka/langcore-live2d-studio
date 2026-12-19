#include "d3d11_texture_loader.hpp"

#include <wincodec.h>

#include <vector>

namespace qitide {

using Microsoft::WRL::ComPtr;

bool LoadPremultipliedTextureD3D11(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const std::filesystem::path& filePath,
    LoadedTextureD3D11& outTexture) {
  outTexture = {};
  if (!device || !context) return false;

  std::error_code ec;
  if (!std::filesystem::is_regular_file(filePath, ec)) return false;

  ComPtr<IWICImagingFactory> factory;
  HRESULT hr = CoCreateInstance(
      CLSID_WICImagingFactory,
      nullptr,
      CLSCTX_INPROC_SERVER,
      IID_PPV_ARGS(&factory));
  if (FAILED(hr) || !factory) return false;

  ComPtr<IWICBitmapDecoder> decoder;
  hr = factory->CreateDecoderFromFilename(
      filePath.wstring().c_str(),
      nullptr,
      GENERIC_READ,
      WICDecodeMetadataCacheOnDemand,
      &decoder);
  if (FAILED(hr) || !decoder) return false;

  ComPtr<IWICBitmapFrameDecode> frame;
  hr = decoder->GetFrame(0, &frame);
  if (FAILED(hr) || !frame) return false;

  UINT width = 0;
  UINT height = 0;
  hr = frame->GetSize(&width, &height);
  if (FAILED(hr) || width == 0 || height == 0) return false;

  // Convert directly to premultiplied RGBA (matches DXGI_FORMAT_R8G8B8A8_UNORM + IsPremultipliedAlpha(true))
  ComPtr<IWICFormatConverter> converter;
  hr = factory->CreateFormatConverter(&converter);
  if (FAILED(hr) || !converter) return false;

  hr = converter->Initialize(
      frame.Get(),
      GUID_WICPixelFormat32bppPRGBA,
      WICBitmapDitherTypeNone,
      nullptr,
      0.0,
      WICBitmapPaletteTypeCustom);
  if (FAILED(hr)) return false;

  const UINT stride = width * 4;
  const UINT byteSize = stride * height;
  std::vector<uint8_t> pixels(byteSize);
  hr = converter->CopyPixels(nullptr, stride, byteSize, pixels.data());
  if (FAILED(hr)) return false;

  D3D11_TEXTURE2D_DESC desc = {};
  desc.Width = width;
  desc.Height = height;
  desc.MipLevels = 0;  // Full mipmap chain for clean minification at arbitrary zoom
  desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_DEFAULT;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
  desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;

  ComPtr<ID3D11Texture2D> tex;
  hr = device->CreateTexture2D(&desc, nullptr, &tex);
  if (FAILED(hr) || !tex) {
    // Fallback to single-level texture if driver refuses mipmap render-target combination
    desc.MipLevels = 1;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    desc.MiscFlags = 0;
    D3D11_SUBRESOURCE_DATA initData = {};
    initData.pSysMem = pixels.data();
    initData.SysMemPitch = stride;
    hr = device->CreateTexture2D(&desc, &initData, &tex);
    if (FAILED(hr) || !tex) return false;

    ComPtr<ID3D11ShaderResourceView> srv;
    hr = device->CreateShaderResourceView(tex.Get(), nullptr, &srv);
    if (FAILED(hr) || !srv) return false;

    outTexture.texture = tex;
    outTexture.srv = srv;
    outTexture.width = width;
    outTexture.height = height;
    return true;
  }

  context->UpdateSubresource(tex.Get(), 0, nullptr, pixels.data(), stride, 0);

  D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
  srvDesc.Format = desc.Format;
  srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
  srvDesc.Texture2D.MostDetailedMip = 0;
  srvDesc.Texture2D.MipLevels = static_cast<UINT>(-1);

  ComPtr<ID3D11ShaderResourceView> srv;
  hr = device->CreateShaderResourceView(tex.Get(), &srvDesc, &srv);
  if (FAILED(hr) || !srv) return false;

  context->GenerateMips(srv.Get());

  outTexture.texture = tex;
  outTexture.srv = srv;
  outTexture.width = width;
  outTexture.height = height;
  return true;
}

}  // namespace qitide
