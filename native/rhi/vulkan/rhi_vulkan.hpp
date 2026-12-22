#pragma once

#include <memory>
#include <string>

#include "../rhi_device.hpp"

namespace langrig::rhi {

// Creates a standalone headless Vulkan 1.2+ RHI device.
// Supports cross-process zero-copy render targets via:
//   - Windows: VK_KHR_external_memory_win32 (SharedHandleType::DxgiNtHandle)
//   - Linux:   VK_KHR_external_memory_fd + VK_EXT_external_memory_dma_buf (SharedHandleType::DmaBufFd)
// Returns nullptr with a clear diagnostic when compiled without LANGRIG_ENABLE_VULKAN
// or when no Vulkan-capable physical device is present.
std::unique_ptr<IRhiDevice> CreateVulkanRhiDevice(
    bool enableDebug = false,
    std::string* outError = nullptr);

// Returns true if this binary was compiled with Vulkan SDK support enabled.
bool IsVulkanBackendCompiled();

}  // namespace langrig::rhi
