#pragma once

#include <memory>
#include <string>

#include "../rhi_device.hpp"

namespace langrig::rhi {

// Creates a standalone headless Apple Metal RHI device (macOS).
// Cross-process zero-copy surfaces use global IOSurfaceID (`SharedHandleType::IosurfaceId`),
// which feeds directly into Flutter macOS `FlutterTexture`, `CVPixelBuffer`, and SyphonMetalServer.
std::unique_ptr<IRhiDevice> CreateMetalRhiDevice(
    bool enableDebug = false,
    std::string* outError = nullptr);

}  // namespace langrig::rhi
