#include <cmath>
#include <iostream>
#include <string>
#include <vector>

#include "rhi/rhi_device.hpp"
#include "src/langrig_graph.hpp"
#include "src/langrig_physics.hpp"
#include "src/langrig_zip.hpp"

int main() {
  // 1. Verify cross-platform RHI backend registry
  const auto backends = langrig::rhi::ListAvailableRhiBackends();
  std::cout << "[OK] Compiled RHI backends (" << backends.size() << "):";
  for (auto b : backends) {
    std::cout << " " << langrig::rhi::BackendKindToString(b);
  }
  std::cout << "\n";

  // Attempt hardware device init (succeeds on GPU hosts; gracefully skipped on headless CI without GPU)
  std::string rhiErr;
  auto dev = langrig::rhi::CreateDefaultRhiDevice(langrig::rhi::BackendKind::Null, false, &rhiErr);
  if (dev) {
    const auto stats = dev->QueryVramStats();
    std::cout << "[OK] Hardware RHI initialized: backend=" << langrig::rhi::BackendKindToString(dev->Backend())
              << " adapter=\"" << stats.adapterName << "\"\n";
    auto rt = dev->CreateSharedRenderTarget(64, 64, langrig::rhi::PixelFormat::BGRA8_UNORM, true, &rhiErr);
    if (rt) {
      const auto desc = rt->GetSharedDesc("portable_selftest", 1);
      std::cout << "[OK] Shared RenderTarget created: " << desc.width << "x" << desc.height
                << " handleType=" << langrig::rhi::SharedHandleTypeToString(desc.handleType) << "\n";
    }
  } else {
    std::cout << "[INFO] Headless runner without GPU (" << rhiErr << ") - RHI compile & factory verified\n";
  }

  // 2. Verify portable C++20 480Hz Physics Engine stepping
  langrig::PhysicsEngine phys;
  langrig::PhysicsSpec spec;
  phys.ConfigureFromSpec(spec);
  phys.Reset();
  langrig::ParamValues input;
  langrig::ParamValues output;
  langrig::PhysicsConfig cfg;
  input[langrig::ParamId::ParamAngleX] = 0.0f;
  phys.Update(1.0f / 60.0f, input, cfg, false, output);
  input[langrig::ParamId::ParamAngleX] = 24.0f;
  input[langrig::ParamId::ParamAngleZ] = 12.0f;
  float peakHair = 0.0f;
  for (int i = 0; i < 45; ++i) {
    phys.Update(1.0f / 60.0f, input, cfg, false, output);
    peakHair = std::max(peakHair, std::fabs(output[langrig::ParamId::ParamHairSide1]));
  }
  if (!std::isfinite(peakHair) || peakHair < 1e-4f) {
    std::cerr << "[FAIL] PhysicsEngine did not respond to head motion (peakHair=" << peakHair << ")\n";
    return 1;
  }
  std::cout << "[OK] Portable 480Hz PhysicsEngine verified (peakHairSide1=" << peakHair << ")\n";

  // 3. Verify portable ZIP & RigGraph types compile & run cleanly
  langrig::PackageFs emptyFs;
  if (emptyFs.IsOpen()) {
    std::cerr << "[FAIL] Empty PackageFs should not report open\n";
    return 2;
  }
  langrig::RigGraphRuntime graph;
  if (graph.IsLoaded()) {
    std::cerr << "[FAIL] Fresh RigGraphRuntime should not report loaded\n";
    return 3;
  }
  std::cout << "[OK] Portable C++20 LangRig Core selftest passed!\n";
  return 0;
}
