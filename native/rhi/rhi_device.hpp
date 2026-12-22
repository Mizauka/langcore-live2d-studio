#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "rhi_types.hpp"

namespace langrig::rhi {

// Platform-agnostic GPU Texture interface (implemented by D3D11, Vulkan, Metal).
class IRhiTexture {
 public:
  virtual ~IRhiTexture() = default;

  virtual uint32_t Width() const = 0;
  virtual uint32_t Height() const = 0;
  virtual PixelFormat Format() const = 0;
  virtual TextureUsage Usage() const = 0;

  // Cross-process sharing descriptor & synchronization primitives
  virtual SharedSurfaceDesc GetSharedDesc(const std::string& surfaceId, uint64_t generation) const = 0;
  virtual bool AcquireSync(uint64_t key, uint32_t timeoutMs) = 0;
  virtual bool ReleaseSync(uint64_t key) = 0;

  // Backend-native handles (ID3D11Texture2D* / ID3D11RenderTargetView* / ID3D11ShaderResourceView* on D3D11)
  virtual void* NativeTexturePtr() const = 0;
  virtual void* NativeRtvPtr() const = 0;
  virtual void* NativeSrvPtr() const = 0;
};

// Platform-agnostic GPU Buffer interface.
class IRhiBuffer {
 public:
  virtual ~IRhiBuffer() = default;

  virtual uint32_t ByteWidth() const = 0;
  virtual bool Update(const void* data, size_t bytes) = 0;
  virtual void* NativeBufferPtr() const = 0;
};

// Platform-agnostic RHI Device interface.
// Core engine modules talk to IRhiDevice; backend implementations live in native/rhi/<backend>/.
class IRhiDevice {
 public:
  virtual ~IRhiDevice() = default;

  virtual BackendKind Backend() const = 0;
  virtual std::string AdapterName() const = 0;
  virtual VramStats QueryVramStats() const = 0;

  virtual std::unique_ptr<IRhiTexture> CreateTexture2D(
      const TextureDesc& desc,
      const void* initialData = nullptr,
      uint32_t initialRowPitch = 0,
      std::string* outError = nullptr) = 0;

  // Allocates an OS cross-process zero-copy render target (DXGI NT Handle / IOSurface / DMA-BUF)
  virtual std::unique_ptr<IRhiTexture> CreateSharedRenderTarget(
      uint32_t width,
      uint32_t height,
      PixelFormat format = PixelFormat::BGRA8_UNORM,
      bool useKeyedMutex = true,
      std::string* outError = nullptr) = 0;

  // Opens an OS cross-process shared surface produced by another process/device (e.g. langrig-core -> Shell)
  virtual std::unique_ptr<IRhiTexture> OpenSharedTexture(
      const SharedSurfaceDesc& desc,
      std::string* outError = nullptr) = 0;

  virtual std::unique_ptr<IRhiBuffer> CreateBuffer(
      const BufferDesc& desc,
      const void* initialData = nullptr,
      std::string* outError = nullptr) = 0;

  virtual bool ClearRenderTarget(IRhiTexture& target, float r, float g, float b, float a) = 0;
  virtual bool CopyTexture(IRhiTexture& dst, IRhiTexture& src) = 0;
  virtual bool ReadbackTexture(IRhiTexture& src, std::vector<uint8_t>& outPixels) = 0;

  virtual void Flush() = 0;
  virtual void TrimMemory() = 0;

  // Escape hatches for incremental migration of complex shader passes
  virtual void* NativeDevicePtr() const = 0;
  virtual void* NativeContextPtr() const = 0;
};

// Enumerates all RHI backends compiled into this binary on the current platform.
std::vector<BackendKind> ListAvailableRhiBackends();

// Factory for the active platform's default hardware backend (D3D11 on Windows, Metal on macOS, Vulkan on Linux).
std::unique_ptr<IRhiDevice> CreateDefaultRhiDevice(
    BackendKind preferred = BackendKind::Null,
    bool enableDebug = false,
    std::string* outError = nullptr);

}  // namespace langrig::rhi
