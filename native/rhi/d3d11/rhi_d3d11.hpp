#pragma once

#include <d3d11.h>

#include <memory>
#include <string>

#include "../rhi_device.hpp"

namespace langrig::rhi {

// Creates a standalone headless D3D11 RHI device (used by langrig-core daemon & offline tools).
std::unique_ptr<IRhiDevice> CreateD3D11RhiDevice(
    bool enableDebug = false,
    std::string* outError = nullptr);

// Wraps an existing D3D11 device & immediate context without taking exclusive ownership.
std::unique_ptr<IRhiDevice> WrapD3D11RhiDevice(
    ID3D11Device* device,
    ID3D11DeviceContext* context,
    std::string* outError = nullptr);

}  // namespace langrig::rhi
