#pragma once

#include <cstdint>
#include <string>

namespace langrig::rhi {

enum class BackendKind : uint8_t {
  Null = 0,
  D3D11 = 1,
  Vulkan = 2,
  Metal = 3,
};

inline const char* BackendKindToString(BackendKind kind) {
  switch (kind) {
    case BackendKind::D3D11: return "d3d11";
    case BackendKind::Vulkan: return "vulkan";
    case BackendKind::Metal: return "metal";
    case BackendKind::Null: return "null";
  }
  return "null";
}

enum class PixelFormat : uint8_t {
  BGRA8_UNORM = 0,
  RGBA8_UNORM = 1,
  R8_UNORM = 2,
  D24_UNORM_S8_UINT = 3,
};

inline const char* PixelFormatToString(PixelFormat fmt) {
  switch (fmt) {
    case PixelFormat::BGRA8_UNORM: return "BGRA8_UNORM";
    case PixelFormat::RGBA8_UNORM: return "RGBA8_UNORM";
    case PixelFormat::R8_UNORM: return "R8_UNORM";
    case PixelFormat::D24_UNORM_S8_UINT: return "D24_UNORM_S8_UINT";
  }
  return "BGRA8_UNORM";
}

enum class TextureUsage : uint32_t {
  None = 0,
  ShaderResource = 1u << 0,
  RenderTarget = 1u << 1,
  DepthStencil = 1u << 2,
  SharedCrossProcess = 1u << 3,
  SharedKeyedMutex = 1u << 4,
  CopySrc = 1u << 5,
  CopyDst = 1u << 6,
};

inline TextureUsage operator|(TextureUsage a, TextureUsage b) {
  return static_cast<TextureUsage>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

inline bool HasUsage(TextureUsage flags, TextureUsage bit) {
  return (static_cast<uint32_t>(flags) & static_cast<uint32_t>(bit)) != 0;
}

enum class BufferUsage : uint32_t {
  Vertex = 1u << 0,
  Index = 1u << 1,
  Constant = 1u << 2,
  Dynamic = 1u << 3,
};

inline BufferUsage operator|(BufferUsage a, BufferUsage b) {
  return static_cast<BufferUsage>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

inline bool HasBufferUsage(BufferUsage flags, BufferUsage bit) {
  return (static_cast<uint32_t>(flags) & static_cast<uint32_t>(bit)) != 0;
}

enum class SharedHandleType : uint8_t {
  None = 0,
  DxgiNtHandle = 1,   // Windows: HANDLE duplicated via DuplicateHandle / OpenSharedResource1
  IosurfaceId = 2,    // macOS: global IOSurfaceID
  DmaBufFd = 3,       // Linux: DMA-BUF file descriptor passed over SCM_RIGHTS
};

inline const char* SharedHandleTypeToString(SharedHandleType t) {
  switch (t) {
    case SharedHandleType::DxgiNtHandle: return "dxgi_nt_handle";
    case SharedHandleType::IosurfaceId: return "iosurface_id";
    case SharedHandleType::DmaBufFd: return "dmabuf_fd";
    case SharedHandleType::None: return "none";
  }
  return "none";
}

struct TextureDesc {
  uint32_t width = 1;
  uint32_t height = 1;
  uint32_t mipLevels = 1;
  PixelFormat format = PixelFormat::BGRA8_UNORM;
  TextureUsage usage = TextureUsage::ShaderResource;
  std::string debugName;
};

struct BufferDesc {
  uint32_t byteWidth = 0;
  BufferUsage usage = BufferUsage::Vertex;
  std::string debugName;
};

// Matches `SharedSurfaceDescriptor` in docs/spec/core-protocol-v1.md
struct SharedSurfaceDesc {
  std::string surfaceId;
  uint32_t width = 0;
  uint32_t height = 0;
  PixelFormat format = PixelFormat::BGRA8_UNORM;
  BackendKind backend = BackendKind::Null;
  SharedHandleType handleType = SharedHandleType::None;
  uint64_t handleValue = 0;  // OS handle / IOSurfaceID / FD integer representation
  std::string syncMode = "keyed_mutex";
  uint64_t generation = 0;
};

struct VramStats {
  std::string adapterName;
  double localUsageMB = 0.0;
  double localBudgetMB = 0.0;
  double sharedUsageMB = 0.0;
};

}  // namespace langrig::rhi
