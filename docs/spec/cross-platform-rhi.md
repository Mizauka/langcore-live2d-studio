# LangRig v2 Cross-Platform C++20 RHI Architecture

`langrig-core` isolates all GPU operations behind the minimal C++20 RHI interface in `native/rhi/rhi_device.hpp` so the exact same pure-C++20 rigging, 480Hz physics, and blend-mode math run seamlessly across Windows, macOS, and Linux.

## Backend Matrix

| OS | Default Backend | Optional Backend | Cross-Process Zero-Copy Surface | Broadcast Output |
|---|---|---|---|---|
| **Windows** | **D3D11** (`native/rhi/d3d11/rhi_d3d11.cpp`) | Vulkan 1.2+ (`LANGRIG_ENABLE_VULKAN`) | DXGI Shared NT Handle + `IDXGIKeyedMutex` (`SharedHandleType::DxgiNtHandle`) | **Spout2** DXGI Shared Texture |
| **macOS** | **Metal** (`native/rhi/metal/rhi_metal.mm`) | Vulkan / MoltenVK | Global `IOSurfaceID` (`SharedHandleType::IosurfaceId`) | **Syphon** (`SyphonMetalServer` backed by `IOSurface`) |
| **Linux** | **Vulkan 1.2+** (`native/rhi/vulkan/rhi_vulkan.cpp`) | — | `VK_EXT_external_memory_dma_buf` FD over `SCM_RIGHTS` (`SharedHandleType::DmaBufFd`) | **PipeWire / OBS Vulkan Capture** |

## Single-Source Cross-Platform Shaders

All character mesh, 27 Photoshop-compatible blend modes, and blit passes live in one canonical HLSL shader source:

- Source: `native/shaders/langrig_common.hlsl`
- **Windows D3D11**: Compiled directly via `D3DCompileFromFile` (`vs_5_0` / `ps_5_0`).
- **Linux / Windows Vulkan**: Compiled to SPIR-V via `dxc -spirv -DLANGRIG_VULKAN=1 -T vs_6_0/ps_6_0`.
- **macOS Metal**: Transpiled from SPIR-V to MSL via `spirv-cross --msl --msl-version 20400`.

## Standalone Native Build (Zero Flutter Dependency)

```bash
cmake -S native -B native/build -DCMAKE_BUILD_TYPE=Release
cmake --build native/build --config Release
./native/build/portable_core_selftest   # or native/build/Release/portable_core_selftest.exe
```

On Windows with Flutter installed, `npm run flutter:build` builds the full stack:
- `qitide_studio.exe` (3-mode Valance UI Shell)
- `langrig-core.exe` (Lean headless C++20 runtime daemon)
- `langrig.exe` (Zero-Node AOT Dart CLI & MCP server)
