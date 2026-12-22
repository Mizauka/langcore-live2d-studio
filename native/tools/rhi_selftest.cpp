#include <d3dcompiler.h>
#include <wrl/client.h>

#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "../rhi/rhi_device.hpp"

int main(int argc, char** argv) {
  std::string err;

  // 1. Create two independent hardware RHI devices (simulating langrig-core process & Flutter Shell process)
  auto devCore = langrig::rhi::CreateDefaultRhiDevice(langrig::rhi::BackendKind::D3D11, false, &err);
  if (!devCore) {
    std::cerr << "[FAIL] Core RHI init failed: " << err << "\n";
    return 1;
  }
  auto devShell = langrig::rhi::CreateDefaultRhiDevice(langrig::rhi::BackendKind::D3D11, false, &err);
  if (!devShell) {
    std::cerr << "[FAIL] Shell RHI init failed: " << err << "\n";
    return 1;
  }

  const auto vram = devCore->QueryVramStats();
  std::cout << "[OK] RHI Backend=" << langrig::rhi::BackendKindToString(devCore->Backend())
            << " Adapter=\"" << vram.adapterName
            << "\" VRAM=" << vram.localUsageMB << "/" << vram.localBudgetMB << " MB\n";

  // 2. Allocate a cross-process DXGI Shared NT Handle + KeyedMutex render target on Core device
  constexpr uint32_t kW = 128, kH = 128;
  auto coreSharedTex = devCore->CreateSharedRenderTarget(
      kW, kH, langrig::rhi::PixelFormat::BGRA8_UNORM, /*useKeyedMutex=*/true, &err);
  if (!coreSharedTex) {
    std::cerr << "[FAIL] CreateSharedRenderTarget failed: " << err << "\n";
    return 2;
  }
  const auto desc = coreSharedTex->GetSharedDesc("studio_main", 1);
  if (desc.handleType != langrig::rhi::SharedHandleType::DxgiNtHandle || desc.handleValue == 0) {
    std::cerr << "[FAIL] Invalid SharedSurfaceDesc handle\n";
    return 3;
  }

  // Write known RGBA color (R=0.25 -> 64, G=0.50 -> 128, B=0.75 -> 191, A=1.0 -> 255) on Core device
  if (!coreSharedTex->AcquireSync(0, 1000)) {
    std::cerr << "[FAIL] Core AcquireSync(0) failed\n";
    return 4;
  }
  if (!devCore->ClearRenderTarget(*coreSharedTex, 0.25f, 0.50f, 0.75f, 1.0f)) {
    std::cerr << "[FAIL] Core ClearRenderTarget failed\n";
    return 5;
  }
  coreSharedTex->ReleaseSync(1);
  devCore->Flush();

  // 3. Open the exact DXGI Shared NT Handle on the independent Shell device & read back pixels
  auto shellOpenedTex = devShell->OpenSharedTexture(desc, &err);
  if (!shellOpenedTex) {
    std::cerr << "[FAIL] Shell OpenSharedTexture failed: " << err << "\n";
    return 6;
  }
  if (!shellOpenedTex->AcquireSync(1, 1000)) {
    std::cerr << "[FAIL] Shell AcquireSync(1) failed\n";
    return 7;
  }
  std::vector<uint8_t> pixels;
  const bool readOk = devShell->ReadbackTexture(*shellOpenedTex, pixels);
  shellOpenedTex->ReleaseSync(0);
  if (!readOk || pixels.size() != kW * kH * 4) {
    std::cerr << "[FAIL] Shell ReadbackTexture failed\n";
    return 8;
  }

  // BGRA8_UNORM expectation: B=191, G=128, R=64, A=255 (+/-1 rounding tolerance)
  const int b = pixels[0], g = pixels[1], r = pixels[2], a = pixels[3];
  if (std::abs(b - 191) > 1 || std::abs(g - 128) > 1 || std::abs(r - 64) > 1 || a != 255) {
    std::cerr << "[FAIL] Shared texture pixel mismatch: BGRA=(" << b << "," << g << "," << r << "," << a << ")\n";
    return 9;
  }
  std::cout << "[OK] Zero-copy DXGI Shared NT Handle + KeyedMutex verified across 2 independent devices! "
            << "BGRA=(" << b << "," << g << "," << r << "," << a << ")\n";

  // 4. Verify single-source cross-platform shader compiles cleanly for all 5 entrypoints
  if (argc >= 2) {
    const std::filesystem::path shaderPath = std::filesystem::u8path(argv[1]);
    struct EntrySpec { const char* entry; const char* target; };
    const EntrySpec entries[] = {
        {"VSMain", "vs_5_0"},
        {"PSMain", "ps_5_0"},
        {"PSBlendMain", "ps_5_0"},
        {"BlitVSMain", "vs_5_0"},
        {"BlitPSMain", "ps_5_0"},
    };
    const UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
    for (const auto& e : entries) {
      Microsoft::WRL::ComPtr<ID3DBlob> blob, errBlob;
      HRESULT hr = ::D3DCompileFromFile(
          shaderPath.wstring().c_str(), nullptr, nullptr, e.entry, e.target, flags, 0, &blob, &errBlob);
      if (FAILED(hr) || !blob) {
        std::cerr << "[FAIL] Shader compile failed (" << e.entry << "/" << e.target << "): "
                  << (errBlob ? static_cast<const char*>(errBlob->GetBufferPointer()) : "unknown") << "\n";
        return 10;
      }
    }
    std::cout << "[OK] All 5 cross-platform shader entrypoints compiled cleanly from " << argv[1] << "\n";
  }

  return 0;
}
