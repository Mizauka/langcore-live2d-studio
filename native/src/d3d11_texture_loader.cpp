#include "d3d11_texture_loader.hpp"

#include <wincodec.h>

#include <algorithm>
#include <vector>

namespace qitide {

using Microsoft::WRL::ComPtr;

bool LoadPremultipliedTextureD3D11(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const std::filesystem::path& filePath,
    LoadedTextureD3D11& outTexture,
    std::vector<uint8_t>* outAlphaMap) {
  outTexture = {};
  if (outAlphaMap) outAlphaMap->clear();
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

  if (outAlphaMap) {
    outAlphaMap->resize(static_cast<size_t>(width) * static_cast<size_t>(height));
    for (size_t i = 0; i < outAlphaMap->size(); ++i) {
      (*outAlphaMap)[i] = pixels[i * 4 + 3];
    }
  }

  D3D11_TEXTURE2D_DESC desc = {};
  desc.Width = width;
  desc.Height = height;
  desc.MipLevels = 0;
  desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_DEFAULT;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
  desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;

  ComPtr<ID3D11Texture2D> tex;
  hr = device->CreateTexture2D(&desc, nullptr, &tex);
  if (FAILED(hr) || !tex) {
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

namespace {

void ConvertToStraightBgra(
    const uint8_t* pixels,
    uint32_t width,
    uint32_t height,
    uint32_t stride,
    bool isBgra,
    bool unpremultiply,
    std::vector<uint8_t>& outBgra) {
  const uint32_t dstStride = width * 4;
  outBgra.resize(static_cast<size_t>(dstStride) * height);
  for (uint32_t y = 0; y < height; ++y) {
    const uint8_t* srcRow = pixels + static_cast<size_t>(y) * stride;
    uint8_t* dstRow = outBgra.data() + static_cast<size_t>(y) * dstStride;
    for (uint32_t x = 0; x < width; ++x) {
      uint8_t r = isBgra ? srcRow[x * 4 + 2] : srcRow[x * 4 + 0];
      uint8_t g = srcRow[x * 4 + 1];
      uint8_t b = isBgra ? srcRow[x * 4 + 0] : srcRow[x * 4 + 2];
      uint8_t a = srcRow[x * 4 + 3];
      if (unpremultiply) {
        if (a == 0) {
          r = g = b = 0;
        } else if (a < 255) {
          r = static_cast<uint8_t>(std::min<int>(255, (static_cast<int>(r) * 255 + a / 2) / a));
          g = static_cast<uint8_t>(std::min<int>(255, (static_cast<int>(g) * 255 + a / 2) / a));
          b = static_cast<uint8_t>(std::min<int>(255, (static_cast<int>(b) * 255 + a / 2) / a));
        }
      }
      dstRow[x * 4 + 0] = b;
      dstRow[x * 4 + 1] = g;
      dstRow[x * 4 + 2] = r;
      dstRow[x * 4 + 3] = a;
    }
  }
}

bool EncodeBgraToIStreamWic(
    IWICImagingFactory* factory,
    IStream* outStream,
    const std::vector<uint8_t>& bgra,
    uint32_t width,
    uint32_t height) {
  const uint32_t dstStride = width * 4;
  ComPtr<IWICBitmapEncoder> encoder;
  HRESULT hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder);
  if (FAILED(hr) || !encoder) return false;

  hr = encoder->Initialize(outStream, WICBitmapEncoderNoCache);
  if (FAILED(hr)) return false;

  ComPtr<IWICBitmapFrameEncode> frame;
  ComPtr<IPropertyBag2> props;
  hr = encoder->CreateNewFrame(&frame, &props);
  if (FAILED(hr) || !frame) return false;

  hr = frame->Initialize(props.Get());
  if (FAILED(hr)) return false;

  hr = frame->SetSize(width, height);
  if (FAILED(hr)) return false;

  WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
  hr = frame->SetPixelFormat(&format);
  if (FAILED(hr)) return false;

  hr = frame->WritePixels(height, dstStride, static_cast<UINT>(bgra.size()),
                          const_cast<BYTE*>(bgra.data()));
  if (FAILED(hr)) return false;

  hr = frame->Commit();
  if (FAILED(hr)) return false;

  hr = encoder->Commit();
  return SUCCEEDED(hr);
}

}  // namespace

bool SavePixelBufferToPngWic(
    const uint8_t* pixels,
    uint32_t width,
    uint32_t height,
    uint32_t stride,
    bool isBgra,
    bool unpremultiply,
    const std::filesystem::path& outPath) {
  if (!pixels || width == 0 || height == 0 || stride < width * 4) return false;

  std::error_code ec;
  if (outPath.has_parent_path()) {
    std::filesystem::create_directories(outPath.parent_path(), ec);
  }

  std::vector<uint8_t> bgra;
  ConvertToStraightBgra(pixels, width, height, stride, isBgra, unpremultiply, bgra);

  ComPtr<IWICImagingFactory> factory;
  HRESULT hr = CoCreateInstance(
      CLSID_WICImagingFactory,
      nullptr,
      CLSCTX_INPROC_SERVER,
      IID_PPV_ARGS(&factory));
  if (FAILED(hr) || !factory) return false;

  ComPtr<IWICStream> stream;
  hr = factory->CreateStream(&stream);
  if (FAILED(hr) || !stream) return false;

  hr = stream->InitializeFromFilename(outPath.wstring().c_str(), GENERIC_WRITE);
  if (FAILED(hr)) return false;

  return EncodeBgraToIStreamWic(factory.Get(), stream.Get(), bgra, width, height);
}

bool EncodePixelBufferToPngWic(
    const uint8_t* pixels,
    uint32_t width,
    uint32_t height,
    uint32_t stride,
    bool isBgra,
    bool unpremultiply,
    std::vector<uint8_t>& outPng) {
  outPng.clear();
  if (!pixels || width == 0 || height == 0 || stride < width * 4) return false;

  std::vector<uint8_t> bgra;
  ConvertToStraightBgra(pixels, width, height, stride, isBgra, unpremultiply, bgra);

  ComPtr<IWICImagingFactory> factory;
  HRESULT hr = CoCreateInstance(
      CLSID_WICImagingFactory,
      nullptr,
      CLSCTX_INPROC_SERVER,
      IID_PPV_ARGS(&factory));
  if (FAILED(hr) || !factory) return false;

  ComPtr<IStream> memStream;
  hr = CreateStreamOnHGlobal(nullptr, TRUE, &memStream);
  if (FAILED(hr) || !memStream) return false;

  if (!EncodeBgraToIStreamWic(factory.Get(), memStream.Get(), bgra, width, height)) {
    return false;
  }

  HGLOBAL hMem = nullptr;
  hr = GetHGlobalFromStream(memStream.Get(), &hMem);
  if (FAILED(hr) || !hMem) return false;

  STATSTG stat = {};
  if (FAILED(memStream->Stat(&stat, STATFLAG_NONAME))) return false;
  const size_t byteLen = static_cast<size_t>(stat.cbSize.QuadPart);
  if (byteLen == 0) return false;

  void* ptr = GlobalLock(hMem);
  if (!ptr) return false;
  outPng.resize(byteLen);
  std::memcpy(outPng.data(), ptr, byteLen);
  GlobalUnlock(hMem);
  return true;
}

}  // namespace qitide
