#include "rhi_vulkan.hpp"

#include <cstring>
#include <vector>

#if defined(LANGRIG_ENABLE_VULKAN)
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#define VK_USE_PLATFORM_WIN32_KHR
#endif
#include <vulkan/vulkan.h>
#if defined(__linux__)
#include <unistd.h>
#endif
#endif

namespace langrig::rhi {

bool IsVulkanBackendCompiled() {
#if defined(LANGRIG_ENABLE_VULKAN)
  return true;
#else
  return false;
#endif
}

#if !defined(LANGRIG_ENABLE_VULKAN)

std::unique_ptr<IRhiDevice> CreateVulkanRhiDevice(bool /*enableDebug*/, std::string* outError) {
  if (outError) {
    *outError = "VULKAN_BACKEND_NOT_COMPILED_INSTALL_VULKAN_SDK";
  }
  return nullptr;
}

#else

namespace {

VkFormat ToVkFormat(PixelFormat fmt) {
  switch (fmt) {
    case PixelFormat::BGRA8_UNORM: return VK_FORMAT_B8G8R8A8_UNORM;
    case PixelFormat::RGBA8_UNORM: return VK_FORMAT_R8G8B8A8_UNORM;
    case PixelFormat::R8_UNORM: return VK_FORMAT_R8_UNORM;
    case PixelFormat::D24_UNORM_S8_UINT: return VK_FORMAT_D24_UNORM_S8_UINT;
  }
  return VK_FORMAT_B8G8R8A8_UNORM;
}

uint32_t BytesPerPixel(PixelFormat fmt) {
  switch (fmt) {
    case PixelFormat::R8_UNORM: return 1;
    default: return 4;
  }
}

uint32_t FindMemoryType(
    VkPhysicalDevice phys,
    uint32_t typeBits,
    VkMemoryPropertyFlags requiredFlags) {
  VkPhysicalDeviceMemoryProperties props = {};
  vkGetPhysicalDeviceMemoryProperties(phys, &props);
  for (uint32_t i = 0; i < props.memoryTypeCount; ++i) {
    if ((typeBits & (1u << i)) != 0 &&
        (props.memoryTypes[i].propertyFlags & requiredFlags) == requiredFlags) {
      return i;
    }
  }
  return UINT32_MAX;
}

class VulkanRhiTexture final : public IRhiTexture {
 public:
  VulkanRhiTexture(
      VkDevice device,
      VkImage image,
      VkDeviceMemory memory,
      VkImageView view,
      uint32_t width,
      uint32_t height,
      PixelFormat format,
      TextureUsage usage,
      SharedHandleType handleType,
      uint64_t handleValue,
      bool ownsSharedHandle)
      : device_(device),
        image_(image),
        memory_(memory),
        view_(view),
        width_(width),
        height_(height),
        format_(format),
        usage_(usage),
        handleType_(handleType),
        handleValue_(handleValue),
        ownsSharedHandle_(ownsSharedHandle) {}

  ~VulkanRhiTexture() override {
    if (ownsSharedHandle_ && handleValue_ != 0) {
#if defined(_WIN32)
      if (handleType_ == SharedHandleType::DxgiNtHandle) {
        ::CloseHandle(reinterpret_cast<HANDLE>(handleValue_));
      }
#elif defined(__linux__)
      if (handleType_ == SharedHandleType::DmaBufFd) {
        ::close(static_cast<int>(handleValue_));
      }
#endif
    }
    if (device_ != VK_NULL_HANDLE) {
      if (view_ != VK_NULL_HANDLE) vkDestroyImageView(device_, view_, nullptr);
      if (image_ != VK_NULL_HANDLE) vkDestroyImage(device_, image_, nullptr);
      if (memory_ != VK_NULL_HANDLE) vkFreeMemory(device_, memory_, nullptr);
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
    desc.backend = BackendKind::Vulkan;
    desc.handleType = handleType_;
    desc.handleValue = handleValue_;
    desc.syncMode = (handleType_ == SharedHandleType::DmaBufFd) ? "timeline_semaphore" : "keyed_mutex";
    desc.generation = generation;
    return desc;
  }

  bool AcquireSync(uint64_t /*key*/, uint32_t /*timeoutMs*/) override { return true; }
  bool ReleaseSync(uint64_t /*key*/) override { return true; }

  void* NativeTexturePtr() const override { return reinterpret_cast<void*>(image_); }
  void* NativeRtvPtr() const override { return reinterpret_cast<void*>(view_); }
  void* NativeSrvPtr() const override { return reinterpret_cast<void*>(view_); }

  VkImage Image() const { return image_; }
  VkImageLayout Layout() const { return layout_; }
  void SetLayout(VkImageLayout l) { layout_ = l; }

 private:
  VkDevice device_ = VK_NULL_HANDLE;
  VkImage image_ = VK_NULL_HANDLE;
  VkDeviceMemory memory_ = VK_NULL_HANDLE;
  VkImageView view_ = VK_NULL_HANDLE;
  uint32_t width_ = 0;
  uint32_t height_ = 0;
  PixelFormat format_ = PixelFormat::BGRA8_UNORM;
  TextureUsage usage_ = TextureUsage::None;
  SharedHandleType handleType_ = SharedHandleType::None;
  uint64_t handleValue_ = 0;
  bool ownsSharedHandle_ = false;
  VkImageLayout layout_ = VK_IMAGE_LAYOUT_UNDEFINED;
};

class VulkanRhiBuffer final : public IRhiBuffer {
 public:
  VulkanRhiBuffer(VkDevice device, VkBuffer buffer, VkDeviceMemory memory, uint32_t byteWidth, void* mapped)
      : device_(device), buffer_(buffer), memory_(memory), byteWidth_(byteWidth), mapped_(mapped) {}

  ~VulkanRhiBuffer() override {
    if (device_ != VK_NULL_HANDLE) {
      if (mapped_) vkUnmapMemory(device_, memory_);
      if (buffer_ != VK_NULL_HANDLE) vkDestroyBuffer(device_, buffer_, nullptr);
      if (memory_ != VK_NULL_HANDLE) vkFreeMemory(device_, memory_, nullptr);
    }
  }

  uint32_t ByteWidth() const override { return byteWidth_; }

  bool Update(const void* data, size_t bytes) override {
    if (!mapped_ || !data || bytes == 0 || bytes > byteWidth_) return false;
    std::memcpy(mapped_, data, bytes);
    return true;
  }

  void* NativeBufferPtr() const override { return reinterpret_cast<void*>(buffer_); }

 private:
  VkDevice device_ = VK_NULL_HANDLE;
  VkBuffer buffer_ = VK_NULL_HANDLE;
  VkDeviceMemory memory_ = VK_NULL_HANDLE;
  uint32_t byteWidth_ = 0;
  void* mapped_ = nullptr;
};

class VulkanRhiDevice final : public IRhiDevice {
 public:
  VulkanRhiDevice(
      VkInstance instance,
      VkPhysicalDevice phys,
      VkDevice device,
      VkQueue queue,
      uint32_t queueFamily,
      VkCommandPool cmdPool,
      std::string adapterName,
      bool hasMemoryBudget,
      bool hasExternalMemory)
      : instance_(instance),
        phys_(phys),
        device_(device),
        queue_(queue),
        queueFamily_(queueFamily),
        cmdPool_(cmdPool),
        adapterName_(std::move(adapterName)),
        hasMemoryBudget_(hasMemoryBudget),
        hasExternalMemory_(hasExternalMemory) {}

  ~VulkanRhiDevice() override {
    if (device_ != VK_NULL_HANDLE) {
      vkDeviceWaitIdle(device_);
      if (cmdPool_ != VK_NULL_HANDLE) vkDestroyCommandPool(device_, cmdPool_, nullptr);
      vkDestroyDevice(device_, nullptr);
    }
    if (instance_ != VK_NULL_HANDLE) {
      vkDestroyInstance(instance_, nullptr);
    }
  }

  BackendKind Backend() const override { return BackendKind::Vulkan; }
  std::string AdapterName() const override { return adapterName_; }

  VramStats QueryVramStats() const override {
    VramStats stats;
    stats.adapterName = adapterName_;
    if (phys_ == VK_NULL_HANDLE) return stats;
    if (hasMemoryBudget_) {
      VkPhysicalDeviceMemoryBudgetPropertiesEXT budget = {};
      budget.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
      VkPhysicalDeviceMemoryProperties2 props2 = {};
      props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
      props2.pNext = &budget;
      vkGetPhysicalDeviceMemoryProperties2(phys_, &props2);
      for (uint32_t i = 0; i < props2.memoryProperties.memoryHeapCount; ++i) {
        if ((props2.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
          stats.localUsageMB += static_cast<double>(budget.heapUsage[i]) / (1024.0 * 1024.0);
          stats.localBudgetMB += static_cast<double>(budget.heapBudget[i]) / (1024.0 * 1024.0);
        } else {
          stats.sharedUsageMB += static_cast<double>(budget.heapUsage[i]) / (1024.0 * 1024.0);
        }
      }
    } else {
      VkPhysicalDeviceMemoryProperties props = {};
      vkGetPhysicalDeviceMemoryProperties(phys_, &props);
      for (uint32_t i = 0; i < props.memoryHeapCount; ++i) {
        if ((props.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
          stats.localBudgetMB += static_cast<double>(props.memoryHeaps[i].size) / (1024.0 * 1024.0);
        }
      }
    }
    return stats;
  }

  std::unique_ptr<IRhiTexture> CreateTexture2D(
      const TextureDesc& desc,
      const void* initialData,
      uint32_t initialRowPitch,
      std::string* outError) override {
    if (desc.width == 0 || desc.height == 0) {
      if (outError) *outError = "VK_INVALID_TEXTURE_DESC";
      return nullptr;
    }
    VkImageCreateInfo imgInfo = {};
    imgInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imgInfo.imageType = VK_IMAGE_TYPE_2D;
    imgInfo.format = ToVkFormat(desc.format);
    imgInfo.extent = {desc.width, desc.height, 1};
    imgInfo.mipLevels = std::max(1u, desc.mipLevels);
    imgInfo.arrayLayers = 1;
    imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imgInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imgInfo.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (HasUsage(desc.usage, TextureUsage::ShaderResource)) imgInfo.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    if (HasUsage(desc.usage, TextureUsage::RenderTarget)) imgInfo.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;

    VkImage image = VK_NULL_HANDLE;
    if (vkCreateImage(device_, &imgInfo, nullptr, &image) != VK_SUCCESS) {
      if (outError) *outError = "VK_CREATE_IMAGE_FAILED";
      return nullptr;
    }

    VkMemoryRequirements memReq = {};
    vkGetImageMemoryRequirements(device_, image, &memReq);
    const uint32_t memType = FindMemoryType(phys_, memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memType == UINT32_MAX) {
      vkDestroyImage(device_, image, nullptr);
      if (outError) *outError = "VK_NO_DEVICE_LOCAL_MEMORY";
      return nullptr;
    }

    VkMemoryAllocateInfo allocInfo = {};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = memType;

    VkDeviceMemory mem = VK_NULL_HANDLE;
    if (vkAllocateMemory(device_, &allocInfo, nullptr, &mem) != VK_SUCCESS ||
        vkBindImageMemory(device_, image, mem, 0) != VK_SUCCESS) {
      if (mem != VK_NULL_HANDLE) vkFreeMemory(device_, mem, nullptr);
      vkDestroyImage(device_, image, nullptr);
      if (outError) *outError = "VK_ALLOC_IMAGE_MEMORY_FAILED";
      return nullptr;
    }

    VkImageViewCreateInfo viewInfo = {};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = imgInfo.format;
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageView view = VK_NULL_HANDLE;
    vkCreateImageView(device_, &viewInfo, nullptr, &view);

    auto tex = std::make_unique<VulkanRhiTexture>(
        device_, image, mem, view, desc.width, desc.height, desc.format, desc.usage,
        SharedHandleType::None, 0, false);

    if (initialData) {
      const uint32_t bpp = BytesPerPixel(desc.format);
      const uint32_t rowBytes = desc.width * bpp;
      const uint32_t srcPitch = (initialRowPitch >= rowBytes) ? initialRowPitch : rowBytes;
      UploadImagePixels(*tex, initialData, srcPitch);
    }
    return tex;
  }

  std::unique_ptr<IRhiTexture> CreateSharedRenderTarget(
      uint32_t width,
      uint32_t height,
      PixelFormat format,
      bool /*useKeyedMutex*/,
      std::string* outError) override {
    if (!hasExternalMemory_) {
      return CreateTexture2D(
          TextureDesc{width, height, 1, format,
                      TextureUsage::RenderTarget | TextureUsage::ShaderResource | TextureUsage::CopySrc,
                      "vk_rt_fallback"},
          nullptr, 0, outError);
    }

    VkExternalMemoryImageCreateInfo extImg = {};
    extImg.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
#if defined(_WIN32)
    extImg.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
#elif defined(__linux__)
    extImg.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
#endif

    VkImageCreateInfo imgInfo = {};
    imgInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imgInfo.pNext = &extImg;
    imgInfo.imageType = VK_IMAGE_TYPE_2D;
    imgInfo.format = ToVkFormat(format);
    imgInfo.extent = {width, height, 1};
    imgInfo.mipLevels = 1;
    imgInfo.arrayLayers = 1;
    imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                    VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    imgInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VkImage image = VK_NULL_HANDLE;
    if (vkCreateImage(device_, &imgInfo, nullptr, &image) != VK_SUCCESS) {
      if (outError) *outError = "VK_CREATE_SHARED_IMAGE_FAILED";
      return nullptr;
    }

    VkMemoryRequirements memReq = {};
    vkGetImageMemoryRequirements(device_, image, &memReq);
    const uint32_t memType = FindMemoryType(phys_, memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    VkExportMemoryAllocateInfo exportAlloc = {};
    exportAlloc.sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO;
    exportAlloc.handleTypes = extImg.handleTypes;

    VkMemoryDedicatedAllocateInfo dedicated = {};
    dedicated.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
    dedicated.pNext = &exportAlloc;
    dedicated.image = image;

    VkMemoryAllocateInfo allocInfo = {};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.pNext = &dedicated;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = memType;

    VkDeviceMemory mem = VK_NULL_HANDLE;
    if (memType == UINT32_MAX ||
        vkAllocateMemory(device_, &allocInfo, nullptr, &mem) != VK_SUCCESS ||
        vkBindImageMemory(device_, image, mem, 0) != VK_SUCCESS) {
      if (mem != VK_NULL_HANDLE) vkFreeMemory(device_, mem, nullptr);
      vkDestroyImage(device_, image, nullptr);
      if (outError) *outError = "VK_EXPORT_MEMORY_ALLOC_FAILED";
      return nullptr;
    }

    SharedHandleType handleType = SharedHandleType::None;
    uint64_t handleValue = 0;
#if defined(_WIN32)
    auto fnGetWin32Handle = reinterpret_cast<PFN_vkGetMemoryWin32HandleKHR>(
        vkGetDeviceProcAddr(device_, "vkGetMemoryWin32HandleKHR"));
    if (fnGetWin32Handle) {
      VkMemoryGetWin32HandleInfoKHR info = {};
      info.sType = VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR;
      info.memory = mem;
      info.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
      HANDLE h = nullptr;
      if (fnGetWin32Handle(device_, &info, &h) == VK_SUCCESS && h != nullptr) {
        handleType = SharedHandleType::DxgiNtHandle;
        handleValue = reinterpret_cast<uint64_t>(h);
      }
    }
#elif defined(__linux__)
    auto fnGetFd = reinterpret_cast<PFN_vkGetMemoryFdKHR>(
        vkGetDeviceProcAddr(device_, "vkGetMemoryFdKHR"));
    if (fnGetFd) {
      VkMemoryGetFdInfoKHR info = {};
      info.sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR;
      info.memory = mem;
      info.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
      int fd = -1;
      if (fnGetFd(device_, &info, &fd) == VK_SUCCESS && fd >= 0) {
        handleType = SharedHandleType::DmaBufFd;
        handleValue = static_cast<uint64_t>(fd);
      }
    }
#endif

    VkImageViewCreateInfo viewInfo = {};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = imgInfo.format;
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageView view = VK_NULL_HANDLE;
    vkCreateImageView(device_, &viewInfo, nullptr, &view);

    return std::make_unique<VulkanRhiTexture>(
        device_, image, mem, view, width, height, format,
        TextureUsage::RenderTarget | TextureUsage::ShaderResource | TextureUsage::SharedCrossProcess,
        handleType, handleValue, handleValue != 0);
  }

  std::unique_ptr<IRhiTexture> OpenSharedTexture(
      const SharedSurfaceDesc& desc,
      std::string* outError) override {
    if (!hasExternalMemory_ || desc.handleValue == 0) {
      if (outError) *outError = "VK_EXTERNAL_MEMORY_IMPORT_UNAVAILABLE";
      return nullptr;
    }

    VkExternalMemoryImageCreateInfo extImg = {};
    extImg.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
#if defined(_WIN32)
    extImg.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
#elif defined(__linux__)
    extImg.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
#endif

    VkImageCreateInfo imgInfo = {};
    imgInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imgInfo.pNext = &extImg;
    imgInfo.imageType = VK_IMAGE_TYPE_2D;
    imgInfo.format = ToVkFormat(desc.format);
    imgInfo.extent = {desc.width, desc.height, 1};
    imgInfo.mipLevels = 1;
    imgInfo.arrayLayers = 1;
    imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                    VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    imgInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VkImage image = VK_NULL_HANDLE;
    if (vkCreateImage(device_, &imgInfo, nullptr, &image) != VK_SUCCESS) {
      if (outError) *outError = "VK_IMPORT_CREATE_IMAGE_FAILED";
      return nullptr;
    }

    VkMemoryRequirements memReq = {};
    vkGetImageMemoryRequirements(device_, image, &memReq);
    const uint32_t memType = FindMemoryType(phys_, memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    VkMemoryDedicatedAllocateInfo dedicated = {};
    dedicated.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
    dedicated.image = image;

    VkMemoryAllocateInfo allocInfo = {};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = memType;

#if defined(_WIN32)
    VkImportMemoryWin32HandleInfoKHR importWin = {};
    importWin.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR;
    importWin.pNext = &dedicated;
    importWin.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
    importWin.handle = reinterpret_cast<HANDLE>(desc.handleValue);
    allocInfo.pNext = &importWin;
#elif defined(__linux__)
    VkImportMemoryFdInfoKHR importFd = {};
    importFd.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR;
    importFd.pNext = &dedicated;
    importFd.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
    importFd.fd = ::dup(static_cast<int>(desc.handleValue));
    allocInfo.pNext = &importFd;
#endif

    VkDeviceMemory mem = VK_NULL_HANDLE;
    if (memType == UINT32_MAX ||
        vkAllocateMemory(device_, &allocInfo, nullptr, &mem) != VK_SUCCESS ||
        vkBindImageMemory(device_, image, mem, 0) != VK_SUCCESS) {
      if (mem != VK_NULL_HANDLE) vkFreeMemory(device_, mem, nullptr);
      vkDestroyImage(device_, image, nullptr);
      if (outError) *outError = "VK_IMPORT_MEMORY_FAILED";
      return nullptr;
    }

    VkImageViewCreateInfo viewInfo = {};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = imgInfo.format;
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageView view = VK_NULL_HANDLE;
    vkCreateImageView(device_, &viewInfo, nullptr, &view);

    return std::make_unique<VulkanRhiTexture>(
        device_, image, mem, view, desc.width, desc.height, desc.format,
        TextureUsage::ShaderResource | TextureUsage::SharedCrossProcess,
        desc.handleType, desc.handleValue, false);
  }

  std::unique_ptr<IRhiBuffer> CreateBuffer(
      const BufferDesc& desc,
      const void* initialData,
      std::string* outError) override {
    if (desc.byteWidth == 0) {
      if (outError) *outError = "VK_INVALID_BUFFER_DESC";
      return nullptr;
    }
    VkBufferCreateInfo bInfo = {};
    bInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bInfo.size = desc.byteWidth;
    bInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (HasBufferUsage(desc.usage, BufferUsage::Vertex)) bInfo.usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    if (HasBufferUsage(desc.usage, BufferUsage::Index)) bInfo.usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    if (HasBufferUsage(desc.usage, BufferUsage::Constant)) bInfo.usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    if (bInfo.usage == 0) bInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;

    VkBuffer buf = VK_NULL_HANDLE;
    if (vkCreateBuffer(device_, &bInfo, nullptr, &buf) != VK_SUCCESS) {
      if (outError) *outError = "VK_CREATE_BUFFER_FAILED";
      return nullptr;
    }
    VkMemoryRequirements memReq = {};
    vkGetBufferMemoryRequirements(device_, buf, &memReq);
    const uint32_t memType = FindMemoryType(
        phys_, memReq.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkMemoryAllocateInfo allocInfo = {};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = memType;

    VkDeviceMemory mem = VK_NULL_HANDLE;
    void* mapped = nullptr;
    if (memType == UINT32_MAX ||
        vkAllocateMemory(device_, &allocInfo, nullptr, &mem) != VK_SUCCESS ||
        vkBindBufferMemory(device_, buf, mem, 0) != VK_SUCCESS ||
        vkMapMemory(device_, mem, 0, desc.byteWidth, 0, &mapped) != VK_SUCCESS) {
      if (mem != VK_NULL_HANDLE) vkFreeMemory(device_, mem, nullptr);
      vkDestroyBuffer(device_, buf, nullptr);
      if (outError) *outError = "VK_ALLOC_BUFFER_MEMORY_FAILED";
      return nullptr;
    }
    if (initialData) {
      std::memcpy(mapped, initialData, desc.byteWidth);
    }
    return std::make_unique<VulkanRhiBuffer>(device_, buf, mem, desc.byteWidth, mapped);
  }

  bool ClearRenderTarget(IRhiTexture& target, float r, float g, float b, float a) override {
    auto* vkTex = dynamic_cast<VulkanRhiTexture*>(&target);
    if (!vkTex) return false;
    return RunOneShot([&](VkCommandBuffer cmd) {
      TransitionImage(cmd, vkTex->Image(), vkTex->Layout(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
      VkClearColorValue val = {};
      val.float32[0] = r;
      val.float32[1] = g;
      val.float32[2] = b;
      val.float32[3] = a;
      VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      vkCmdClearColorImage(cmd, vkTex->Image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &val, 1, &range);
      TransitionImage(cmd, vkTex->Image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL);
      vkTex->SetLayout(VK_IMAGE_LAYOUT_GENERAL);
    });
  }

  bool CopyTexture(IRhiTexture& dst, IRhiTexture& src) override {
    auto* dTex = dynamic_cast<VulkanRhiTexture*>(&dst);
    auto* sTex = dynamic_cast<VulkanRhiTexture*>(&src);
    if (!dTex || !sTex) return false;
    return RunOneShot([&](VkCommandBuffer cmd) {
      TransitionImage(cmd, sTex->Image(), sTex->Layout(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
      TransitionImage(cmd, dTex->Image(), dTex->Layout(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
      VkImageCopy region = {};
      region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      region.extent = {std::min(sTex->Width(), dTex->Width()), std::min(sTex->Height(), dTex->Height()), 1};
      vkCmdCopyImage(cmd, sTex->Image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     dTex->Image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
      sTex->SetLayout(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
      dTex->SetLayout(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    });
  }

  bool ReadbackTexture(IRhiTexture& src, std::vector<uint8_t>& outPixels) override {
    outPixels.clear();
    auto* sTex = dynamic_cast<VulkanRhiTexture*>(&src);
    if (!sTex) return false;
    const uint32_t bpp = BytesPerPixel(sTex->Format());
    const VkDeviceSize totalBytes = static_cast<VkDeviceSize>(sTex->Width()) * sTex->Height() * bpp;

    VkBufferCreateInfo bInfo = {};
    bInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bInfo.size = totalBytes;
    bInfo.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VkBuffer staging = VK_NULL_HANDLE;
    if (vkCreateBuffer(device_, &bInfo, nullptr, &staging) != VK_SUCCESS) return false;
    VkMemoryRequirements memReq = {};
    vkGetBufferMemoryRequirements(device_, staging, &memReq);
    const uint32_t memType = FindMemoryType(
        phys_, memReq.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkMemoryAllocateInfo allocInfo = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, memReq.size, memType};
    VkDeviceMemory mem = VK_NULL_HANDLE;
    if (memType == UINT32_MAX ||
        vkAllocateMemory(device_, &allocInfo, nullptr, &mem) != VK_SUCCESS ||
        vkBindBufferMemory(device_, staging, mem, 0) != VK_SUCCESS) {
      if (mem != VK_NULL_HANDLE) vkFreeMemory(device_, mem, nullptr);
      vkDestroyBuffer(device_, staging, nullptr);
      return false;
    }

    const bool ok = RunOneShot([&](VkCommandBuffer cmd) {
      TransitionImage(cmd, sTex->Image(), sTex->Layout(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
      VkBufferImageCopy region = {};
      region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      region.imageExtent = {sTex->Width(), sTex->Height(), 1};
      vkCmdCopyImageToBuffer(cmd, sTex->Image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, staging, 1, &region);
      sTex->SetLayout(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    });

    if (ok) {
      void* mapped = nullptr;
      if (vkMapMemory(device_, mem, 0, totalBytes, 0, &mapped) == VK_SUCCESS && mapped) {
        outPixels.resize(static_cast<size_t>(totalBytes));
        std::memcpy(outPixels.data(), mapped, static_cast<size_t>(totalBytes));
        vkUnmapMemory(device_, mem);
      }
    }
    vkDestroyBuffer(device_, staging, nullptr);
    vkFreeMemory(device_, mem, nullptr);
    return ok && outPixels.size() == static_cast<size_t>(totalBytes);
  }

  void Flush() override {
    if (queue_ != VK_NULL_HANDLE) vkQueueWaitIdle(queue_);
  }

  void TrimMemory() override {
    if (device_ != VK_NULL_HANDLE) vkDeviceWaitIdle(device_);
  }

  void* NativeDevicePtr() const override { return reinterpret_cast<void*>(device_); }
  void* NativeContextPtr() const override { return reinterpret_cast<void*>(queue_); }

 private:
  template <typename Fn>
  bool RunOneShot(Fn&& record) {
    VkCommandBufferAllocateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    info.commandPool = cmdPool_;
    info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    info.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (vkAllocateCommandBuffers(device_, &info, &cmd) != VK_SUCCESS) return false;
    VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                      VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
    vkBeginCommandBuffer(cmd, &begin);
    record(cmd);
    vkEndCommandBuffer(cmd);
    VkSubmitInfo submit = {};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    const bool ok = (vkQueueSubmit(queue_, 1, &submit, VK_NULL_HANDLE) == VK_SUCCESS);
    vkQueueWaitIdle(queue_);
    vkFreeCommandBuffers(device_, cmdPool_, 1, &cmd);
    return ok;
  }

  static void TransitionImage(VkCommandBuffer cmd, VkImage img, VkImageLayout oldL, VkImageLayout newL) {
    if (oldL == newL) return;
    VkImageMemoryBarrier barrier = {};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = oldL;
    barrier.newLayout = newL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = img;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    barrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT;
    barrier.dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &barrier);
  }

  void UploadImagePixels(VulkanRhiTexture& tex, const void* src, uint32_t srcPitch) {
    const uint32_t bpp = BytesPerPixel(tex.Format());
    const uint32_t rowBytes = tex.Width() * bpp;
    const VkDeviceSize totalBytes = static_cast<VkDeviceSize>(rowBytes) * tex.Height();
    auto staging = CreateBuffer(BufferDesc{static_cast<uint32_t>(totalBytes), BufferUsage::Dynamic, "vk_upload"},
                                nullptr, nullptr);
    if (!staging) return;
    std::vector<uint8_t> packed(static_cast<size_t>(totalBytes));
    const auto* srcBytes = static_cast<const uint8_t*>(src);
    for (uint32_t y = 0; y < tex.Height(); ++y) {
      std::memcpy(packed.data() + y * rowBytes, srcBytes + y * srcPitch, rowBytes);
    }
    staging->Update(packed.data(), packed.size());
    RunOneShot([&](VkCommandBuffer cmd) {
      TransitionImage(cmd, tex.Image(), tex.Layout(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
      VkBufferImageCopy region = {};
      region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      region.imageExtent = {tex.Width(), tex.Height(), 1};
      vkCmdCopyBufferToImage(cmd, reinterpret_cast<VkBuffer>(staging->NativeBufferPtr()),
                             tex.Image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
      TransitionImage(cmd, tex.Image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
      tex.SetLayout(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    });
  }

  VkInstance instance_ = VK_NULL_HANDLE;
  VkPhysicalDevice phys_ = VK_NULL_HANDLE;
  VkDevice device_ = VK_NULL_HANDLE;
  VkQueue queue_ = VK_NULL_HANDLE;
  uint32_t queueFamily_ = 0;
  VkCommandPool cmdPool_ = VK_NULL_HANDLE;
  std::string adapterName_;
  bool hasMemoryBudget_ = false;
  bool hasExternalMemory_ = false;
};

}  // namespace

std::unique_ptr<IRhiDevice> CreateVulkanRhiDevice(bool /*enableDebug*/, std::string* outError) {
  VkApplicationInfo appInfo = {};
  appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  appInfo.pApplicationName = "LangRig Core";
  appInfo.applicationVersion = VK_MAKE_VERSION(2, 0, 0);
  appInfo.pEngineName = "LangRig RHI";
  appInfo.engineVersion = VK_MAKE_VERSION(2, 0, 0);
  appInfo.apiVersion = VK_API_VERSION_1_2;

  VkInstanceCreateInfo instInfo = {};
  instInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  instInfo.pApplicationInfo = &appInfo;

  VkInstance instance = VK_NULL_HANDLE;
  if (vkCreateInstance(&instInfo, nullptr, &instance) != VK_SUCCESS || instance == VK_NULL_HANDLE) {
    if (outError) *outError = "VK_CREATE_INSTANCE_FAILED";
    return nullptr;
  }

  uint32_t gpuCount = 0;
  vkEnumeratePhysicalDevices(instance, &gpuCount, nullptr);
  if (gpuCount == 0) {
    vkDestroyInstance(instance, nullptr);
    if (outError) *outError = "VK_NO_PHYSICAL_DEVICE";
    return nullptr;
  }
  std::vector<VkPhysicalDevice> gpus(gpuCount);
  vkEnumeratePhysicalDevices(instance, &gpuCount, gpus.data());

  VkPhysicalDevice chosen = gpus[0];
  VkPhysicalDeviceProperties chosenProps = {};
  for (auto gpu : gpus) {
    VkPhysicalDeviceProperties p = {};
    vkGetPhysicalDeviceProperties(gpu, &p);
    if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
      chosen = gpu;
      chosenProps = p;
      break;
    }
    chosenProps = p;
  }

  uint32_t qCount = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(chosen, &qCount, nullptr);
  std::vector<VkQueueFamilyProperties> qProps(qCount);
  vkGetPhysicalDeviceQueueFamilyProperties(chosen, &qCount, qProps.data());
  uint32_t graphicsFamily = UINT32_MAX;
  for (uint32_t i = 0; i < qCount; ++i) {
    if ((qProps[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0) {
      graphicsFamily = i;
      break;
    }
  }
  if (graphicsFamily == UINT32_MAX) {
    vkDestroyInstance(instance, nullptr);
    if (outError) *outError = "VK_NO_GRAPHICS_QUEUE_FAMILY";
    return nullptr;
  }

  uint32_t extCount = 0;
  vkEnumerateDeviceExtensionProperties(chosen, nullptr, &extCount, nullptr);
  std::vector<VkExtensionProperties> availExts(extCount);
  vkEnumerateDeviceExtensionProperties(chosen, nullptr, &extCount, availExts.data());
  auto hasExt = [&](const char* name) {
    for (const auto& e : availExts) {
      if (std::strcmp(e.extensionName, name) == 0) return true;
    }
    return false;
  };

  std::vector<const char*> enabledExts;
  bool hasBudget = hasExt(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
  if (hasBudget) enabledExts.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);

  bool hasExtMem = false;
#if defined(_WIN32)
  if (hasExt(VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME)) {
    enabledExts.push_back(VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME);
    hasExtMem = true;
  }
#elif defined(__linux__)
  if (hasExt(VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME) &&
      hasExt(VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME)) {
    enabledExts.push_back(VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME);
    enabledExts.push_back(VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME);
    hasExtMem = true;
  }
#endif

  float prio = 1.0f;
  VkDeviceQueueCreateInfo qInfo = {};
  qInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
  qInfo.queueFamilyIndex = graphicsFamily;
  qInfo.queueCount = 1;
  qInfo.pQueuePriorities = &prio;

  VkDeviceCreateInfo devInfo = {};
  devInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
  devInfo.queueCreateInfoCount = 1;
  devInfo.pQueueCreateInfos = &qInfo;
  devInfo.enabledExtensionCount = static_cast<uint32_t>(enabledExts.size());
  devInfo.ppEnabledExtensionNames = enabledExts.data();

  VkDevice device = VK_NULL_HANDLE;
  if (vkCreateDevice(chosen, &devInfo, nullptr, &device) != VK_SUCCESS || device == VK_NULL_HANDLE) {
    vkDestroyInstance(instance, nullptr);
    if (outError) *outError = "VK_CREATE_DEVICE_FAILED";
    return nullptr;
  }

  VkQueue queue = VK_NULL_HANDLE;
  vkGetDeviceQueue(device, graphicsFamily, 0, &queue);

  VkCommandPoolCreateInfo poolInfo = {};
  poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  poolInfo.queueFamilyIndex = graphicsFamily;
  poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  VkCommandPool cmdPool = VK_NULL_HANDLE;
  if (vkCreateCommandPool(device, &poolInfo, nullptr, &cmdPool) != VK_SUCCESS) {
    vkDestroyDevice(device, nullptr);
    vkDestroyInstance(instance, nullptr);
    if (outError) *outError = "VK_CREATE_COMMAND_POOL_FAILED";
    return nullptr;
  }

  return std::make_unique<VulkanRhiDevice>(
      instance, chosen, device, queue, graphicsFamily, cmdPool,
      std::string(chosenProps.deviceName), hasBudget, hasExtMem);
}

#endif  // LANGRIG_ENABLE_VULKAN

}  // namespace langrig::rhi
