#include "rhi_metal.hpp"

#if defined(__APPLE__)

#import <CoreFoundation/CoreFoundation.h>
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#import <Metal/Metal.h>

#include <algorithm>
#include <cstring>

namespace langrig::rhi {

namespace {

MTLPixelFormat ToMetalFormat(PixelFormat fmt) {
  switch (fmt) {
    case PixelFormat::BGRA8_UNORM: return MTLPixelFormatBGRA8Unorm;
    case PixelFormat::RGBA8_UNORM: return MTLPixelFormatRGBA8Unorm;
    case PixelFormat::R8_UNORM: return MTLPixelFormatR8Unorm;
    case PixelFormat::D24_UNORM_S8_UINT: return MTLPixelFormatDepth32Float_Stencil8;
  }
  return MTLPixelFormatBGRA8Unorm;
}

uint32_t BytesPerPixel(PixelFormat fmt) {
  switch (fmt) {
    case PixelFormat::R8_UNORM: return 1;
    default: return 4;
  }
}

uint32_t ToIoSurfacePixelFormat(PixelFormat fmt) {
  switch (fmt) {
    case PixelFormat::RGBA8_UNORM: return 'RGBA';
    case PixelFormat::BGRA8_UNORM:
    default: return 'BGRA';
  }
}

class MetalRhiTexture final : public IRhiTexture {
 public:
  MetalRhiTexture(
      id<MTLTexture> texture,
      IOSurfaceRef ioSurface,
      uint32_t width,
      uint32_t height,
      PixelFormat format,
      TextureUsage usage)
      : texture_(texture),
        ioSurface_(ioSurface),
        width_(width),
        height_(height),
        format_(format),
        usage_(usage) {}

  ~MetalRhiTexture() override {
    texture_ = nil;
    if (ioSurface_) {
      CFRelease(ioSurface_);
      ioSurface_ = nullptr;
    }
  }

  uint32_t Width() const override { return width_; }
  uint32_t Height() const override { return height_; }
  PixelFormat Format() const override { return format_; }
  TextureUsage Usage() const override { return usage_; }

  SharedSurfaceDesc GetSharedDesc(const std::string& surfaceId, uint64_t generation) const override {
    SharedSurfaceDesc desc;
    desc.surfaceId = surfaceId;
    desc.width = width_;
    desc.height = height_;
    desc.format = format_;
    desc.backend = BackendKind::Metal;
    desc.handleType = ioSurface_ ? SharedHandleType::IosurfaceId : SharedHandleType::None;
    desc.handleValue = ioSurface_ ? static_cast<uint64_t>(IOSurfaceGetID(ioSurface_)) : 0;
    desc.syncMode = "mtl_shared_event";
    desc.generation = generation;
    return desc;
  }

  bool AcquireSync(uint64_t /*key*/, uint32_t /*timeoutMs*/) override {
    if (ioSurface_) IOSurfaceLock(ioSurface_, 0, nullptr);
    return true;
  }

  bool ReleaseSync(uint64_t /*key*/) override {
    if (ioSurface_) IOSurfaceUnlock(ioSurface_, 0, nullptr);
    return true;
  }

  void* NativeTexturePtr() const override { return (__bridge void*)texture_; }
  void* NativeRtvPtr() const override { return (__bridge void*)texture_; }
  void* NativeSrvPtr() const override { return (__bridge void*)texture_; }

  id<MTLTexture> Texture() const { return texture_; }

 private:
  id<MTLTexture> texture_ = nil;
  IOSurfaceRef ioSurface_ = nullptr;
  uint32_t width_ = 0;
  uint32_t height_ = 0;
  PixelFormat format_ = PixelFormat::BGRA8_UNORM;
  TextureUsage usage_ = TextureUsage::None;
};

class MetalRhiBuffer final : public IRhiBuffer {
 public:
  MetalRhiBuffer(id<MTLBuffer> buffer, uint32_t byteWidth)
      : buffer_(buffer), byteWidth_(byteWidth) {}

  uint32_t ByteWidth() const override { return byteWidth_; }

  bool Update(const void* data, size_t bytes) override {
    if (!buffer_ || !data || bytes == 0 || bytes > byteWidth_) return false;
    std::memcpy([buffer_ contents], data, bytes);
    return true;
  }

  void* NativeBufferPtr() const override { return (__bridge void*)buffer_; }

 private:
  id<MTLBuffer> buffer_ = nil;
  uint32_t byteWidth_ = 0;
};

class MetalRhiDevice final : public IRhiDevice {
 public:
  MetalRhiDevice(id<MTLDevice> device, id<MTLCommandQueue> queue)
      : device_(device), queue_(queue) {
    if (device_ && [device_ name]) {
      adapterName_ = [[device_ name] UTF8String];
    }
  }

  BackendKind Backend() const override { return BackendKind::Metal; }
  std::string AdapterName() const override { return adapterName_; }

  VramStats QueryVramStats() const override {
    VramStats stats;
    stats.adapterName = adapterName_;
    if (!device_) return stats;
    stats.localBudgetMB = static_cast<double>([device_ recommendedMaxWorkingSetSize]) / (1024.0 * 1024.0);
    stats.localUsageMB = static_cast<double>([device_ currentAllocatedSize]) / (1024.0 * 1024.0);
    return stats;
  }

  std::unique_ptr<IRhiTexture> CreateTexture2D(
      const TextureDesc& desc,
      const void* initialData,
      uint32_t initialRowPitch,
      std::string* outError) override {
    if (!device_ || desc.width == 0 || desc.height == 0) {
      if (outError) *outError = "MTL_INVALID_TEXTURE_DESC";
      return nullptr;
    }
    MTLTextureDescriptor* td =
        [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:ToMetalFormat(desc.format)
                                                           width:desc.width
                                                          height:desc.height
                                                       mipmapped:(desc.mipLevels > 1)];
    td.storageMode = MTLStorageModeShared;
    MTLTextureUsage usage = MTLTextureUsageShaderRead;
    if (HasUsage(desc.usage, TextureUsage::RenderTarget)) usage |= MTLTextureUsageRenderTarget;
    td.usage = usage;

    id<MTLTexture> tex = [device_ newTextureWithDescriptor:td];
    if (!tex) {
      if (outError) *outError = "MTL_CREATE_TEXTURE_FAILED";
      return nullptr;
    }
    if (initialData) {
      const uint32_t bpp = BytesPerPixel(desc.format);
      const uint32_t rowBytes = (initialRowPitch >= desc.width * bpp) ? initialRowPitch : desc.width * bpp;
      [tex replaceRegion:MTLRegionMake2D(0, 0, desc.width, desc.height)
             mipmapLevel:0
               withBytes:initialData
             bytesPerRow:rowBytes];
    }
    return std::make_unique<MetalRhiTexture>(tex, nullptr, desc.width, desc.height, desc.format, desc.usage);
  }

  std::unique_ptr<IRhiTexture> CreateSharedRenderTarget(
      uint32_t width,
      uint32_t height,
      PixelFormat format,
      bool /*useKeyedMutex*/,
      std::string* outError) override {
    if (!device_ || width == 0 || height == 0) {
      if (outError) *outError = "MTL_INVALID_SHARED_DESC";
      return nullptr;
    }
    const uint32_t bpp = BytesPerPixel(format);
    const uint32_t bytesPerRow = width * bpp;
    NSDictionary* props = @{
      (__bridge NSString*)kIOSurfaceWidth : @(width),
      (__bridge NSString*)kIOSurfaceHeight : @(height),
      (__bridge NSString*)kIOSurfaceBytesPerElement : @(bpp),
      (__bridge NSString*)kIOSurfaceBytesPerRow : @(bytesPerRow),
      (__bridge NSString*)kIOSurfaceAllocSize : @(bytesPerRow * height),
      (__bridge NSString*)kIOSurfacePixelFormat : @(ToIoSurfacePixelFormat(format)),
      (__bridge NSString*)kIOSurfaceIsGlobal : @YES,
    };
    IOSurfaceRef surface = IOSurfaceCreate((__bridge CFDictionaryRef)props);
    if (!surface) {
      if (outError) *outError = "IOSURFACE_CREATE_FAILED";
      return nullptr;
    }

    MTLTextureDescriptor* td =
        [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:ToMetalFormat(format)
                                                           width:width
                                                          height:height
                                                       mipmapped:NO];
    td.storageMode = MTLStorageModeManaged;
    td.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
    id<MTLTexture> tex = [device_ newTextureWithDescriptor:td iosurface:surface plane:0];
    if (!tex) {
      CFRelease(surface);
      if (outError) *outError = "MTL_IOSURFACE_TEXTURE_FAILED";
      return nullptr;
    }
    return std::make_unique<MetalRhiTexture>(
        tex, surface, width, height, format,
        TextureUsage::RenderTarget | TextureUsage::ShaderResource | TextureUsage::SharedCrossProcess);
  }

  std::unique_ptr<IRhiTexture> OpenSharedTexture(
      const SharedSurfaceDesc& desc,
      std::string* outError) override {
    if (!device_ || desc.handleType != SharedHandleType::IosurfaceId || desc.handleValue == 0) {
      if (outError) *outError = "MTL_INVALID_IOSURFACE_ID";
      return nullptr;
    }
    IOSurfaceRef surface = IOSurfaceLookup(static_cast<IOSurfaceID>(desc.handleValue));
    if (!surface) {
      if (outError) *outError = "IOSURFACE_LOOKUP_FAILED";
      return nullptr;
    }
    const uint32_t w = static_cast<uint32_t>(IOSurfaceGetWidth(surface));
    const uint32_t h = static_cast<uint32_t>(IOSurfaceGetHeight(surface));
    MTLTextureDescriptor* td =
        [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:ToMetalFormat(desc.format)
                                                           width:w
                                                          height:h
                                                       mipmapped:NO];
    td.storageMode = MTLStorageModeManaged;
    td.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
    id<MTLTexture> tex = [device_ newTextureWithDescriptor:td iosurface:surface plane:0];
    if (!tex) {
      CFRelease(surface);
      if (outError) *outError = "MTL_OPEN_IOSURFACE_FAILED";
      return nullptr;
    }
    return std::make_unique<MetalRhiTexture>(
        tex, surface, w, h, desc.format,
        TextureUsage::ShaderResource | TextureUsage::SharedCrossProcess);
  }

  std::unique_ptr<IRhiBuffer> CreateBuffer(
      const BufferDesc& desc,
      const void* initialData,
      std::string* outError) override {
    if (!device_ || desc.byteWidth == 0) {
      if (outError) *outError = "MTL_INVALID_BUFFER_DESC";
      return nullptr;
    }
    id<MTLBuffer> buf = initialData
                            ? [device_ newBufferWithBytes:initialData
                                                   length:desc.byteWidth
                                                  options:MTLResourceStorageModeShared]
                            : [device_ newBufferWithLength:desc.byteWidth
                                                   options:MTLResourceStorageModeShared];
    if (!buf) {
      if (outError) *outError = "MTL_CREATE_BUFFER_FAILED";
      return nullptr;
    }
    return std::make_unique<MetalRhiBuffer>(buf, desc.byteWidth);
  }

  bool ClearRenderTarget(IRhiTexture& target, float r, float g, float b, float a) override {
    auto* mTex = dynamic_cast<MetalRhiTexture*>(&target);
    if (!mTex || !queue_) return false;
    @autoreleasepool {
      id<MTLCommandBuffer> cb = [queue_ commandBuffer];
      MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
      rp.colorAttachments[0].texture = mTex->Texture();
      rp.colorAttachments[0].loadAction = MTLLoadActionClear;
      rp.colorAttachments[0].storeAction = MTLStoreActionStore;
      rp.colorAttachments[0].clearColor = MTLClearColorMake(r, g, b, a);
      id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
      [enc endEncoding];
      [cb commit];
      [cb waitUntilCompleted];
    }
    return true;
  }

  bool CopyTexture(IRhiTexture& dst, IRhiTexture& src) override {
    auto* dTex = dynamic_cast<MetalRhiTexture*>(&dst);
    auto* sTex = dynamic_cast<MetalRhiTexture*>(&src);
    if (!dTex || !sTex || !queue_) return false;
    @autoreleasepool {
      id<MTLCommandBuffer> cb = [queue_ commandBuffer];
      id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
      [blit copyFromTexture:sTex->Texture()
                sourceSlice:0
                sourceLevel:0
               sourceOrigin:MTLOriginMake(0, 0, 0)
                 sourceSize:MTLSizeMake(std::min(sTex->Width(), dTex->Width()),
                                        std::min(sTex->Height(), dTex->Height()), 1)
                  toTexture:dTex->Texture()
           destinationSlice:0
           destinationLevel:0
          destinationOrigin:MTLOriginMake(0, 0, 0)];
      [blit endEncoding];
      [cb commit];
      [cb waitUntilCompleted];
    }
    return true;
  }

  bool ReadbackTexture(IRhiTexture& src, std::vector<uint8_t>& outPixels) override {
    outPixels.clear();
    auto* sTex = dynamic_cast<MetalRhiTexture*>(&src);
    if (!sTex || !queue_) return false;
    @autoreleasepool {
      if (sTex->Texture().storageMode == MTLStorageModeManaged) {
        id<MTLCommandBuffer> cb = [queue_ commandBuffer];
        id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
        [blit synchronizeResource:sTex->Texture()];
        [blit endEncoding];
        [cb commit];
        [cb waitUntilCompleted];
      }
      const uint32_t bpp = BytesPerPixel(sTex->Format());
      const uint32_t rowBytes = sTex->Width() * bpp;
      outPixels.resize(static_cast<size_t>(rowBytes) * sTex->Height());
      [sTex->Texture() getBytes:outPixels.data()
                    bytesPerRow:rowBytes
                     fromRegion:MTLRegionMake2D(0, 0, sTex->Width(), sTex->Height())
                    mipmapLevel:0];
    }
    return true;
  }

  void Flush() override {
    if (!queue_) return;
    @autoreleasepool {
      id<MTLCommandBuffer> cb = [queue_ commandBuffer];
      [cb commit];
      [cb waitUntilCompleted];
    }
  }

  void TrimMemory() override {}

  void* NativeDevicePtr() const override { return (__bridge void*)device_; }
  void* NativeContextPtr() const override { return (__bridge void*)queue_; }

 private:
  id<MTLDevice> device_ = nil;
  id<MTLCommandQueue> queue_ = nil;
  std::string adapterName_;
};

}  // namespace

std::unique_ptr<IRhiDevice> CreateMetalRhiDevice(bool /*enableDebug*/, std::string* outError) {
  @autoreleasepool {
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
    if (!dev) {
      if (outError) *outError = "MTL_NO_SYSTEM_DEFAULT_DEVICE";
      return nullptr;
    }
    id<MTLCommandQueue> queue = [dev newCommandQueue];
    if (!queue) {
      if (outError) *outError = "MTL_CREATE_COMMAND_QUEUE_FAILED";
      return nullptr;
    }
    return std::make_unique<MetalRhiDevice>(dev, queue);
  }
}

}  // namespace langrig::rhi

#endif  // __APPLE__
