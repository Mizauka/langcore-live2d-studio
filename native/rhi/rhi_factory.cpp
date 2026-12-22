#include "rhi_device.hpp"

#include "vulkan/rhi_vulkan.hpp"

#if defined(_WIN32)
#include "d3d11/rhi_d3d11.hpp"
#endif

#if defined(__APPLE__)
#include "metal/rhi_metal.hpp"
#endif

namespace langrig::rhi {

std::vector<BackendKind> ListAvailableRhiBackends() {
  std::vector<BackendKind> list;
#if defined(_WIN32)
  list.push_back(BackendKind::D3D11);
#endif
#if defined(__APPLE__)
  list.push_back(BackendKind::Metal);
#endif
  if (IsVulkanBackendCompiled()) {
    list.push_back(BackendKind::Vulkan);
  }
  return list;
}

std::unique_ptr<IRhiDevice> CreateDefaultRhiDevice(
    BackendKind preferred,
    bool enableDebug,
    std::string* outError) {
  if (preferred == BackendKind::D3D11) {
#if defined(_WIN32)
    return CreateD3D11RhiDevice(enableDebug, outError);
#else
    if (outError) *outError = "RHI_D3D11_WINDOWS_ONLY";
    return nullptr;
#endif
  }

  if (preferred == BackendKind::Metal) {
#if defined(__APPLE__)
    return CreateMetalRhiDevice(enableDebug, outError);
#else
    if (outError) *outError = "RHI_METAL_MACOS_ONLY";
    return nullptr;
#endif
  }

  if (preferred == BackendKind::Vulkan) {
    return CreateVulkanRhiDevice(enableDebug, outError);
  }

  // Auto-select platform default hardware backend
#if defined(_WIN32)
  auto d3d = CreateD3D11RhiDevice(enableDebug, outError);
  if (d3d) return d3d;
  if (IsVulkanBackendCompiled()) {
    return CreateVulkanRhiDevice(enableDebug, outError);
  }
  return nullptr;
#elif defined(__APPLE__)
  auto mtl = CreateMetalRhiDevice(enableDebug, outError);
  if (mtl) return mtl;
  if (IsVulkanBackendCompiled()) {
    return CreateVulkanRhiDevice(enableDebug, outError);
  }
  return nullptr;
#else
  return CreateVulkanRhiDevice(enableDebug, outError);
#endif
}

}  // namespace langrig::rhi
