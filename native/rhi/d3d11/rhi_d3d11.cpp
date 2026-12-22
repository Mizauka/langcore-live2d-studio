#include "rhi_d3d11.hpp"

#include <d3d11_1.h>
#include <dxgi1_4.h>
#include <windows.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>

namespace langrig::rhi {

namespace {

using Microsoft::WRL::ComPtr;

DXGI_FORMAT ToDxgiFormat(PixelFormat fmt) {
  switch (fmt) {
    case PixelFormat::BGRA8_UNORM: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case PixelFormat::RGBA8_UNORM: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case PixelFormat::R8_UNORM: return DXGI_FORMAT_R8_UNORM;
    case PixelFormat::D24_UNORM_S8_UINT: return DXGI_FORMAT_D24_UNORM_S8_UINT;
  }
  return DXGI_FORMAT_B8G8R8A8_UNORM;
}

PixelFormat FromDxgiFormat(DXGI_FORMAT fmt) {
  switch (fmt) {
    case DXGI_FORMAT_R8G8B8A8_UNORM: return PixelFormat::RGBA8_UNORM;
    case DXGI_FORMAT_R8_UNORM: return PixelFormat::R8_UNORM;
    case DXGI_FORMAT_D24_UNORM_S8_UINT: return PixelFormat::D24_UNORM_S8_UINT;
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    default:
      return PixelFormat::BGRA8_UNORM;
  }
}

uint32_t BytesPerPixel(PixelFormat fmt) {
  return (fmt == PixelFormat::R8_UNORM) ? 1u : 4u;
}

std::string WideToUtf8(const wchar_t* wstr) {
  if (!wstr || !*wstr) return {};
  const int n = ::WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
  if (n <= 1) return {};
  std::string out(static_cast<size_t>(n - 1), '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), n, nullptr, nullptr);
  return out;
}

class D3D11RhiTexture final : public IRhiTexture {
 public:
  D3D11RhiTexture(
      ComPtr<ID3D11Texture2D> tex,
      ComPtr<ID3D11RenderTargetView> rtv,
      ComPtr<ID3D11ShaderResourceView> srv,
      ComPtr<IDXGIKeyedMutex> mutex,
      HANDLE sharedNtHandle,
      bool ownsNtHandle,
      uint32_t width,
      uint32_t height,
      PixelFormat format,
      TextureUsage usage)
      : tex_(std::move(tex)),
        rtv_(std::move(rtv)),
        srv_(std::move(srv)),
        mutex_(std::move(mutex)),
        sharedNtHandle_(sharedNtHandle),
        ownsNtHandle_(ownsNtHandle),
        width_(width),
        height_(height),
        format_(format),
        usage_(usage) {}

  ~D3D11RhiTexture() override {
    if (ownsNtHandle_ && sharedNtHandle_ != nullptr && sharedNtHandle_ != INVALID_HANDLE_VALUE) {
      ::CloseHandle(sharedNtHandle_);
      sharedNtHandle_ = nullptr;
    }
  }

  uint32_t Width() const override { return width_; }
  uint32_t Height() const override { return height_; }
  PixelFormat Format() const override { return format_; }
  TextureUsage Usage() const override { return usage_; }

  SharedSurfaceDesc GetSharedDesc(const std::string& surfaceId, uint64_t generation) const override {
    SharedSurfaceDesc d;
    d.surfaceId = surfaceId;
    d.width = width_;
    d.height = height_;
    d.format = format_;
    d.backend = BackendKind::D3D11;
    if (sharedNtHandle_ != nullptr && sharedNtHandle_ != INVALID_HANDLE_VALUE) {
      d.handleType = SharedHandleType::DxgiNtHandle;
      d.handleValue = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(sharedNtHandle_));
      d.syncMode = mutex_ ? "keyed_mutex" : "none";
    }
    d.generation = generation;
    return d;
  }

  bool AcquireSync(uint64_t key, uint32_t timeoutMs) override {
    if (!mutex_) return true;
    return SUCCEEDED(mutex_->AcquireSync(key, timeoutMs));
  }

  bool ReleaseSync(uint64_t key) override {
    if (!mutex_) return true;
    return SUCCEEDED(mutex_->ReleaseSync(key));
  }

  void* NativeTexturePtr() const override { return tex_.Get(); }
  void* NativeRtvPtr() const override { return rtv_.Get(); }
  void* NativeSrvPtr() const override { return srv_.Get(); }

 private:
  ComPtr<ID3D11Texture2D> tex_;
  ComPtr<ID3D11RenderTargetView> rtv_;
  ComPtr<ID3D11ShaderResourceView> srv_;
  ComPtr<IDXGIKeyedMutex> mutex_;
  HANDLE sharedNtHandle_ = nullptr;
  bool ownsNtHandle_ = false;
  uint32_t width_ = 0;
  uint32_t height_ = 0;
  PixelFormat format_ = PixelFormat::BGRA8_UNORM;
  TextureUsage usage_ = TextureUsage::None;
};

class D3D11RhiBuffer final : public IRhiBuffer {
 public:
  D3D11RhiBuffer(ComPtr<ID3D11DeviceContext> ctx, ComPtr<ID3D11Buffer> buf, uint32_t byteWidth, bool dynamic)
      : ctx_(std::move(ctx)), buf_(std::move(buf)), byteWidth_(byteWidth), dynamic_(dynamic) {}

  uint32_t ByteWidth() const override { return byteWidth_; }

  bool Update(const void* data, size_t bytes) override {
    if (!ctx_ || !buf_ || !data || bytes == 0 || bytes > byteWidth_) return false;
    if (dynamic_) {
      D3D11_MAPPED_SUBRESOURCE mapped = {};
      if (FAILED(ctx_->Map(buf_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
      std::memcpy(mapped.pData, data, bytes);
      ctx_->Unmap(buf_.Get(), 0);
      return true;
    }
    ctx_->UpdateSubresource(buf_.Get(), 0, nullptr, data, 0, 0);
    return true;
  }

  void* NativeBufferPtr() const override { return buf_.Get(); }

 private:
  ComPtr<ID3D11DeviceContext> ctx_;
  ComPtr<ID3D11Buffer> buf_;
  uint32_t byteWidth_ = 0;
  bool dynamic_ = false;
};

class D3D11RhiDevice final : public IRhiDevice {
 public:
  D3D11RhiDevice(ComPtr<ID3D11Device> dev, ComPtr<ID3D11DeviceContext> ctx)
      : dev_(std::move(dev)), ctx_(std::move(ctx)) {
    QueryAdapterMeta();
  }

  BackendKind Backend() const override { return BackendKind::D3D11; }
  std::string AdapterName() const override { return adapterName_; }

  VramStats QueryVramStats() const override {
    VramStats st;
    st.adapterName = adapterName_;
    if (adapter3_) {
      DXGI_QUERY_VIDEO_MEMORY_INFO localInfo = {};
      if (SUCCEEDED(adapter3_->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &localInfo))) {
        st.localUsageMB = static_cast<double>(localInfo.CurrentUsage) / (1024.0 * 1024.0);
        st.localBudgetMB = static_cast<double>(localInfo.Budget) / (1024.0 * 1024.0);
      }
      DXGI_QUERY_VIDEO_MEMORY_INFO sharedInfo = {};
      if (SUCCEEDED(adapter3_->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &sharedInfo))) {
        st.sharedUsageMB = static_cast<double>(sharedInfo.CurrentUsage) / (1024.0 * 1024.0);
      }
    }
    return st;
  }

  std::unique_ptr<IRhiTexture> CreateTexture2D(
      const TextureDesc& desc,
      const void* initialData,
      uint32_t initialRowPitch,
      std::string* outError) override {
    if (!dev_ || desc.width == 0 || desc.height == 0) {
      if (outError) *outError = "RHI_INVALID_TEXTURE_DESC";
      return nullptr;
    }

    D3D11_TEXTURE2D_DESC td = {};
    td.Width = desc.width;
    td.Height = desc.height;
    td.MipLevels = std::max(1u, desc.mipLevels);
    td.ArraySize = 1;
    td.Format = ToDxgiFormat(desc.format);
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;

    if (HasUsage(desc.usage, TextureUsage::ShaderResource)) td.BindFlags |= D3D11_BIND_SHADER_RESOURCE;
    if (HasUsage(desc.usage, TextureUsage::RenderTarget)) td.BindFlags |= D3D11_BIND_RENDER_TARGET;
    if (HasUsage(desc.usage, TextureUsage::DepthStencil)) td.BindFlags |= D3D11_BIND_DEPTH_STENCIL;
    if (HasUsage(desc.usage, TextureUsage::SharedCrossProcess)) {
      td.MiscFlags |= D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
      if (HasUsage(desc.usage, TextureUsage::SharedKeyedMutex)) {
        td.MiscFlags |= D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
      } else {
        td.MiscFlags |= D3D11_RESOURCE_MISC_SHARED;
      }
    }

    D3D11_SUBRESOURCE_DATA initSub = {};
    const D3D11_SUBRESOURCE_DATA* initPtr = nullptr;
    if (initialData != nullptr) {
      initSub.pSysMem = initialData;
      initSub.SysMemPitch = initialRowPitch > 0 ? initialRowPitch : (desc.width * BytesPerPixel(desc.format));
      initPtr = &initSub;
    }

    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(dev_->CreateTexture2D(&td, initPtr, &tex)) || !tex) {
      if (outError) *outError = "D3D11_CREATE_TEXTURE2D_FAILED";
      return nullptr;
    }

    ComPtr<ID3D11RenderTargetView> rtv;
    if (HasUsage(desc.usage, TextureUsage::RenderTarget)) {
      if (FAILED(dev_->CreateRenderTargetView(tex.Get(), nullptr, &rtv))) {
        if (outError) *outError = "D3D11_CREATE_RTV_FAILED";
        return nullptr;
      }
    }

    ComPtr<ID3D11ShaderResourceView> srv;
    if (HasUsage(desc.usage, TextureUsage::ShaderResource)) {
      if (FAILED(dev_->CreateShaderResourceView(tex.Get(), nullptr, &srv))) {
        if (outError) *outError = "D3D11_CREATE_SRV_FAILED";
        return nullptr;
      }
    }

    ComPtr<IDXGIKeyedMutex> mutex;
    HANDLE ntHandle = nullptr;
    bool ownsNtHandle = false;
    if (HasUsage(desc.usage, TextureUsage::SharedCrossProcess)) {
      if (HasUsage(desc.usage, TextureUsage::SharedKeyedMutex)) {
        tex.As(&mutex);
      }
      ComPtr<IDXGIResource1> res1;
      if (FAILED(tex.As(&res1)) || !res1) {
        if (outError) *outError = "DXGI_RESOURCE1_QI_FAILED";
        return nullptr;
      }
      const HRESULT hrH = res1->CreateSharedHandle(
          nullptr,
          DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
          nullptr,
          &ntHandle);
      if (FAILED(hrH) || !ntHandle) {
        if (outError) *outError = "DXGI_CREATE_SHARED_NT_HANDLE_FAILED";
        return nullptr;
      }
      ownsNtHandle = true;
    }

    return std::make_unique<D3D11RhiTexture>(
        std::move(tex),
        std::move(rtv),
        std::move(srv),
        std::move(mutex),
        ntHandle,
        ownsNtHandle,
        desc.width,
        desc.height,
        desc.format,
        desc.usage);
  }

  std::unique_ptr<IRhiTexture> CreateSharedRenderTarget(
      uint32_t width,
      uint32_t height,
      PixelFormat format,
      bool useKeyedMutex,
      std::string* outError) override {
    TextureDesc d;
    d.width = width;
    d.height = height;
    d.mipLevels = 1;
    d.format = format;
    d.usage = TextureUsage::RenderTarget | TextureUsage::ShaderResource |
              TextureUsage::SharedCrossProcess | TextureUsage::CopySrc;
    if (useKeyedMutex) {
      d.usage = d.usage | TextureUsage::SharedKeyedMutex;
    }
    return CreateTexture2D(d, nullptr, 0, outError);
  }

  std::unique_ptr<IRhiTexture> OpenSharedTexture(
      const SharedSurfaceDesc& desc,
      std::string* outError) override {
    if (!dev_ || desc.handleType != SharedHandleType::DxgiNtHandle || desc.handleValue == 0) {
      if (outError) *outError = "RHI_INVALID_SHARED_SURFACE_DESC";
      return nullptr;
    }
    ComPtr<ID3D11Device1> dev1;
    if (FAILED(dev_.As(&dev1)) || !dev1) {
      if (outError) *outError = "D3D11_DEVICE1_NOT_AVAILABLE";
      return nullptr;
    }
    HANDLE h = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(desc.handleValue));
    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(dev1->OpenSharedResource1(h, IID_PPV_ARGS(&tex))) || !tex) {
      if (outError) *outError = "D3D11_OPEN_SHARED_NT_HANDLE_FAILED";
      return nullptr;
    }
    D3D11_TEXTURE2D_DESC td = {};
    tex->GetDesc(&td);

    ComPtr<ID3D11ShaderResourceView> srv;
    if ((td.BindFlags & D3D11_BIND_SHADER_RESOURCE) != 0) {
      dev_->CreateShaderResourceView(tex.Get(), nullptr, &srv);
    }
    ComPtr<ID3D11RenderTargetView> rtv;
    if ((td.BindFlags & D3D11_BIND_RENDER_TARGET) != 0) {
      dev_->CreateRenderTargetView(tex.Get(), nullptr, &rtv);
    }
    ComPtr<IDXGIKeyedMutex> mutex;
    tex.As(&mutex);

    TextureUsage usage = TextureUsage::SharedCrossProcess;
    if (srv) usage = usage | TextureUsage::ShaderResource;
    if (rtv) usage = usage | TextureUsage::RenderTarget;
    if (mutex) usage = usage | TextureUsage::SharedKeyedMutex;

    return std::make_unique<D3D11RhiTexture>(
        std::move(tex),
        std::move(rtv),
        std::move(srv),
        std::move(mutex),
        h,
        false,  // Caller owns the opened NT handle lifetime
        td.Width,
        td.Height,
        FromDxgiFormat(td.Format),
        usage);
  }

  std::unique_ptr<IRhiBuffer> CreateBuffer(
      const BufferDesc& desc,
      const void* initialData,
      std::string* outError) override {
    if (!dev_ || desc.byteWidth == 0) {
      if (outError) *outError = "RHI_INVALID_BUFFER_DESC";
      return nullptr;
    }
    const bool isDynamic = HasBufferUsage(desc.usage, BufferUsage::Dynamic);
    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = desc.byteWidth;
    bd.Usage = isDynamic ? D3D11_USAGE_DYNAMIC : (initialData ? D3D11_USAGE_IMMUTABLE : D3D11_USAGE_DEFAULT);
    if (HasBufferUsage(desc.usage, BufferUsage::Constant)) {
      bd.BindFlags |= D3D11_BIND_CONSTANT_BUFFER;
      bd.ByteWidth = (bd.ByteWidth + 15u) & ~15u;
      if (!isDynamic) bd.Usage = D3D11_USAGE_DEFAULT;
    }
    if (HasBufferUsage(desc.usage, BufferUsage::Vertex)) bd.BindFlags |= D3D11_BIND_VERTEX_BUFFER;
    if (HasBufferUsage(desc.usage, BufferUsage::Index)) bd.BindFlags |= D3D11_BIND_INDEX_BUFFER;
    if (isDynamic) bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

    D3D11_SUBRESOURCE_DATA initSub = {initialData, 0, 0};
    ComPtr<ID3D11Buffer> buf;
    if (FAILED(dev_->CreateBuffer(&bd, initialData ? &initSub : nullptr, &buf)) || !buf) {
      if (outError) *outError = "D3D11_CREATE_BUFFER_FAILED";
      return nullptr;
    }
    return std::make_unique<D3D11RhiBuffer>(ctx_, std::move(buf), bd.ByteWidth, isDynamic);
  }

  bool ClearRenderTarget(IRhiTexture& target, float r, float g, float b, float a) override {
    auto* rtv = static_cast<ID3D11RenderTargetView*>(target.NativeRtvPtr());
    if (!ctx_ || !rtv) return false;
    const float rgba[4] = {r, g, b, a};
    ctx_->ClearRenderTargetView(rtv, rgba);
    return true;
  }

  bool CopyTexture(IRhiTexture& dst, IRhiTexture& src) override {
    auto* dTex = static_cast<ID3D11Texture2D*>(dst.NativeTexturePtr());
    auto* sTex = static_cast<ID3D11Texture2D*>(src.NativeTexturePtr());
    if (!ctx_ || !dTex || !sTex) return false;
    ctx_->CopyResource(dTex, sTex);
    return true;
  }

  bool ReadbackTexture(IRhiTexture& src, std::vector<uint8_t>& outPixels) override {
    outPixels.clear();
    auto* sTex = static_cast<ID3D11Texture2D*>(src.NativeTexturePtr());
    if (!dev_ || !ctx_ || !sTex) return false;

    D3D11_TEXTURE2D_DESC td = {};
    sTex->GetDesc(&td);
    D3D11_TEXTURE2D_DESC stDesc = td;
    stDesc.MipLevels = 1;
    stDesc.ArraySize = 1;
    stDesc.Usage = D3D11_USAGE_STAGING;
    stDesc.BindFlags = 0;
    stDesc.MiscFlags = 0;
    stDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(dev_->CreateTexture2D(&stDesc, nullptr, &staging)) || !staging) return false;
    ctx_->CopyResource(staging.Get(), sTex);

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    if (FAILED(ctx_->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return false;
    const uint32_t bpp = BytesPerPixel(src.Format());
    const size_t rowBytes = static_cast<size_t>(td.Width) * bpp;
    outPixels.resize(rowBytes * td.Height);
    const auto* srcPtr = static_cast<const uint8_t*>(mapped.pData);
    for (uint32_t y = 0; y < td.Height; ++y) {
      std::memcpy(outPixels.data() + y * rowBytes, srcPtr + y * mapped.RowPitch, rowBytes);
    }
    ctx_->Unmap(staging.Get(), 0);
    return true;
  }

  void Flush() override {
    if (ctx_) ctx_->Flush();
  }

  void TrimMemory() override {
    if (!dev_) return;
    ComPtr<IDXGIDevice3> dxgiDev3;
    if (SUCCEEDED(dev_.As(&dxgiDev3)) && dxgiDev3) {
      dxgiDev3->Trim();
    }
  }

  void* NativeDevicePtr() const override { return dev_.Get(); }
  void* NativeContextPtr() const override { return ctx_.Get(); }

 private:
  void QueryAdapterMeta() {
    if (!dev_) return;
    ComPtr<IDXGIDevice> dxgiDev;
    if (FAILED(dev_.As(&dxgiDev)) || !dxgiDev) return;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(dxgiDev->GetAdapter(&adapter)) || !adapter) return;
    DXGI_ADAPTER_DESC desc = {};
    if (SUCCEEDED(adapter->GetDesc(&desc))) {
      adapterName_ = WideToUtf8(desc.Description);
    }
    adapter.As(&adapter3_);
  }

  ComPtr<ID3D11Device> dev_;
  ComPtr<ID3D11DeviceContext> ctx_;
  ComPtr<IDXGIAdapter3> adapter3_;
  std::string adapterName_;
};

}  // namespace

std::unique_ptr<IRhiDevice> CreateD3D11RhiDevice(bool enableDebug, std::string* outError) {
  UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
  if (enableDebug) flags |= D3D11_CREATE_DEVICE_DEBUG;

  static constexpr D3D_FEATURE_LEVEL kLevels[] = {
      D3D_FEATURE_LEVEL_11_1,
      D3D_FEATURE_LEVEL_11_0,
  };
  ComPtr<ID3D11Device> dev;
  ComPtr<ID3D11DeviceContext> ctx;
  D3D_FEATURE_LEVEL achieved = D3D_FEATURE_LEVEL_11_0;
  HRESULT hr = ::D3D11CreateDevice(
      nullptr,
      D3D_DRIVER_TYPE_HARDWARE,
      nullptr,
      flags,
      kLevels,
      ARRAYSIZE(kLevels),
      D3D11_SDK_VERSION,
      &dev,
      &achieved,
      &ctx);
  if (FAILED(hr) && enableDebug) {
    flags &= ~D3D11_CREATE_DEVICE_DEBUG;
    hr = ::D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        flags,
        kLevels,
        ARRAYSIZE(kLevels),
        D3D11_SDK_VERSION,
        &dev,
        &achieved,
        &ctx);
  }
  if (FAILED(hr) || !dev || !ctx) {
    if (outError) *outError = "D3D11_CREATE_DEVICE_FAILED";
    return nullptr;
  }
  return std::make_unique<D3D11RhiDevice>(std::move(dev), std::move(ctx));
}

std::unique_ptr<IRhiDevice> WrapD3D11RhiDevice(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    std::string* outError) {
  if (!device || !context) {
    if (outError) *outError = "D3D11_NULL_WRAP_PTR";
    return nullptr;
  }
  return std::make_unique<D3D11RhiDevice>(ComPtr<ID3D11Device>(device), ComPtr<ID3D11DeviceContext>(context));
}

std::unique_ptr<IRhiDevice> CreateDefaultRhiDevice(
    BackendKind preferred,
    bool enableDebug,
    std::string* outError) {
  if (preferred == BackendKind::Null || preferred == BackendKind::D3D11) {
    return CreateD3D11RhiDevice(enableDebug, outError);
  }
  if (outError) {
    *outError = std::string("RHI_BACKEND_NOT_BUILT_YET:") + BackendKindToString(preferred);
  }
  return nullptr;
}

}  // namespace langrig::rhi
