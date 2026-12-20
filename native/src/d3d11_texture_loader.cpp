#include "d3d11_texture_loader.hpp"

#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace qitide {

using Microsoft::WRL::ComPtr;

namespace {

HRESULT EnsureWicFactory(IWICImagingFactory* reusable, ComPtr<IWICImagingFactory>& owned, IWICImagingFactory*& outPtr) {
  if (reusable) {
    outPtr = reusable;
    return S_OK;
  }
  HRESULT hr = CoCreateInstance(
      CLSID_WICImagingFactory,
      nullptr,
      CLSCTX_INPROC_SERVER,
      IID_PPV_ARGS(&owned));
  outPtr = owned.Get();
  return hr;
}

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

bool EncodeBgraPtrToIStreamWic(
    IWICImagingFactory* factory,
    IStream* outStream,
    const uint8_t* bgraPtr,
    uint32_t width,
    uint32_t height,
    uint32_t stride) {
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

  const size_t totalBytes = static_cast<size_t>(stride) * height;
  hr = frame->WritePixels(height, stride, static_cast<UINT>(totalBytes),
                          const_cast<BYTE*>(bgraPtr));
  if (FAILED(hr)) return false;

  hr = frame->Commit();
  if (FAILED(hr)) return false;

  hr = encoder->Commit();
  return SUCCEEDED(hr);
}

}  // namespace

bool DecodePremultipliedImageWic(
    IWICImagingFactory* reusableFactory,
    const std::filesystem::path& filePath,
    uint32_t maxTextureSize,
    bool extractAlphaMap,
    DecodedPremulImage& outImage) {
  outImage = {};

  std::error_code ec;
  if (!std::filesystem::is_regular_file(filePath, ec)) return false;

  ComPtr<IWICImagingFactory> ownedFactory;
  IWICImagingFactory* factory = nullptr;
  if (FAILED(EnsureWicFactory(reusableFactory, ownedFactory, factory)) || !factory) {
    return false;
  }

  ComPtr<IWICBitmapDecoder> decoder;
  HRESULT hr = factory->CreateDecoderFromFilename(
      filePath.wstring().c_str(),
      nullptr,
      GENERIC_READ,
      WICDecodeMetadataCacheOnDemand,
      &decoder);
  if (FAILED(hr) || !decoder) return false;

  ComPtr<IWICBitmapFrameDecode> frame;
  hr = decoder->GetFrame(0, &frame);
  if (FAILED(hr) || !frame) return false;

  UINT srcWidth = 0;
  UINT srcHeight = 0;
  hr = frame->GetSize(&srcWidth, &srcHeight);
  if (FAILED(hr) || srcWidth == 0 || srcHeight == 0) return false;

  UINT dstWidth = srcWidth;
  UINT dstHeight = srcHeight;
  ComPtr<IWICBitmapSource> source = frame;

  // Optional max texture resolution cap for 6-8 GB VRAM GPUs: scale cleanly in straight alpha
  // BEFORE converting to premultiplied RGBA so transparent boundaries never darken.
  if (maxTextureSize > 0 && (srcWidth > maxTextureSize || srcHeight > maxTextureSize)) {
    const double scale = std::min(
        static_cast<double>(maxTextureSize) / static_cast<double>(srcWidth),
        static_cast<double>(maxTextureSize) / static_cast<double>(srcHeight));
    dstWidth = std::max<UINT>(1u, static_cast<UINT>(std::lround(srcWidth * scale)));
    dstHeight = std::max<UINT>(1u, static_cast<UINT>(std::lround(srcHeight * scale)));

    ComPtr<IWICBitmapScaler> scaler;
    hr = factory->CreateBitmapScaler(&scaler);
    if (SUCCEEDED(hr) && scaler) {
      hr = scaler->Initialize(source.Get(), dstWidth, dstHeight, WICBitmapInterpolationModeHighQualityCubic);
      if (SUCCEEDED(hr)) {
        source = scaler;
      } else {
        dstWidth = srcWidth;
        dstHeight = srcHeight;
      }
    } else {
      dstWidth = srcWidth;
      dstHeight = srcHeight;
    }
  }

  ComPtr<IWICFormatConverter> converter;
  hr = factory->CreateFormatConverter(&converter);
  if (FAILED(hr) || !converter) return false;

  hr = converter->Initialize(
      source.Get(),
      GUID_WICPixelFormat32bppPRGBA,
      WICBitmapDitherTypeNone,
      nullptr,
      0.0,
      WICBitmapPaletteTypeCustom);
  if (FAILED(hr)) return false;

  const UINT stride = dstWidth * 4;
  const size_t byteSize = static_cast<size_t>(stride) * dstHeight;
  outImage.pixels.resize(byteSize);
  hr = converter->CopyPixels(nullptr, stride, static_cast<UINT>(byteSize), outImage.pixels.data());
  if (FAILED(hr)) {
    outImage = {};
    return false;
  }

  outImage.width = dstWidth;
  outImage.height = dstHeight;
  outImage.srcWidth = srcWidth;
  outImage.srcHeight = srcHeight;

  if (extractAlphaMap) {
    const size_t pixCount = static_cast<size_t>(dstWidth) * static_cast<size_t>(dstHeight);
    outImage.alphaMap.resize(pixCount);
    const uint8_t* p = outImage.pixels.data();
    uint8_t* a = outImage.alphaMap.data();
    for (size_t i = 0; i < pixCount; ++i) {
      a[i] = p[i * 4 + 3];
    }
  }

  return true;
}

bool UploadPremultipliedTextureD3D11(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const DecodedPremulImage& image,
    LoadedTextureD3D11& outTexture) {
  outTexture = {};
  if (!device || !context || image.width == 0 || image.height == 0) return false;
  const UINT stride = image.width * 4;
  if (image.pixels.size() < static_cast<size_t>(stride) * image.height) return false;

  D3D11_TEXTURE2D_DESC desc = {};
  desc.Width = image.width;
  desc.Height = image.height;
  desc.MipLevels = 0;
  desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_DEFAULT;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
  desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;

  ComPtr<ID3D11Texture2D> tex;
  HRESULT hr = device->CreateTexture2D(&desc, nullptr, &tex);
  if (FAILED(hr) || !tex) {
    desc.MipLevels = 1;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    desc.MiscFlags = 0;
    D3D11_SUBRESOURCE_DATA initData = {};
    initData.pSysMem = image.pixels.data();
    initData.SysMemPitch = stride;
    hr = device->CreateTexture2D(&desc, &initData, &tex);
    if (FAILED(hr) || !tex) return false;

    ComPtr<ID3D11ShaderResourceView> srv;
    hr = device->CreateShaderResourceView(tex.Get(), nullptr, &srv);
    if (FAILED(hr) || !srv) return false;

    outTexture.texture = tex;
    outTexture.srv = srv;
    outTexture.width = image.width;
    outTexture.height = image.height;
    return true;
  }

  context->UpdateSubresource(tex.Get(), 0, nullptr, image.pixels.data(), stride, 0);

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
  outTexture.width = image.width;
  outTexture.height = image.height;
  return true;
}

bool LoadPremultipliedTextureD3D11(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    const std::filesystem::path& filePath,
    LoadedTextureD3D11& outTexture,
    std::vector<uint8_t>* outAlphaMap,
    uint32_t maxTextureSize,
    IWICImagingFactory* reusableFactory) {
  outTexture = {};
  if (outAlphaMap) outAlphaMap->clear();
  if (!device || !context) return false;

  DecodedPremulImage img;
  if (!DecodePremultipliedImageWic(
          reusableFactory, filePath, maxTextureSize, outAlphaMap != nullptr, img)) {
    return false;
  }
  if (!UploadPremultipliedTextureD3D11(device, context, img, outTexture)) {
    return false;
  }
  if (outAlphaMap) {
    *outAlphaMap = std::move(img.alphaMap);
  }
  return true;
}

bool SavePixelBufferToPngWicWithFactory(
    IWICImagingFactory* reusableFactory,
    const uint8_t* pixels,
    uint32_t width,
    uint32_t height,
    uint32_t stride,
    bool isBgra,
    bool unpremultiply,
    const std::filesystem::path& outPath) {
  if (!pixels || width == 0 || height == 0 || stride < width * 4) return false;

  std::error_code ec;
  if (outPath.has_parent_path() && !std::filesystem::exists(outPath.parent_path(), ec)) {
    std::filesystem::create_directories(outPath.parent_path(), ec);
  }

  ComPtr<IWICImagingFactory> ownedFactory;
  IWICImagingFactory* factory = nullptr;
  if (FAILED(EnsureWicFactory(reusableFactory, ownedFactory, factory)) || !factory) {
    return false;
  }

  ComPtr<IWICStream> stream;
  HRESULT hr = factory->CreateStream(&stream);
  if (FAILED(hr) || !stream) return false;

  hr = stream->InitializeFromFilename(outPath.wstring().c_str(), GENERIC_WRITE);
  if (FAILED(hr)) return false;

  // Zero-copy fast path for straight-alpha tightly packed BGRA buffers (used by parallel PSD unpack).
  if (isBgra && !unpremultiply && stride == width * 4) {
    return EncodeBgraPtrToIStreamWic(factory, stream.Get(), pixels, width, height, stride);
  }

  std::vector<uint8_t> bgra;
  ConvertToStraightBgra(pixels, width, height, stride, isBgra, unpremultiply, bgra);
  return EncodeBgraPtrToIStreamWic(factory, stream.Get(), bgra.data(), width, height, width * 4);
}

bool SavePixelBufferToPngWic(
    const uint8_t* pixels,
    uint32_t width,
    uint32_t height,
    uint32_t stride,
    bool isBgra,
    bool unpremultiply,
    const std::filesystem::path& outPath) {
  return SavePixelBufferToPngWicWithFactory(
      nullptr, pixels, width, height, stride, isBgra, unpremultiply, outPath);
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

  bool encOk = false;
  if (isBgra && !unpremultiply && stride == width * 4) {
    encOk = EncodeBgraPtrToIStreamWic(factory.Get(), memStream.Get(), pixels, width, height, stride);
  } else {
    std::vector<uint8_t> bgra;
    ConvertToStraightBgra(pixels, width, height, stride, isBgra, unpremultiply, bgra);
    encOk = EncodeBgraPtrToIStreamWic(factory.Get(), memStream.Get(), bgra.data(), width, height, width * 4);
  }
  if (!encOk) return false;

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
