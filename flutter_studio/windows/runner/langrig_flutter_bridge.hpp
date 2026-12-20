#ifndef RUNNER_LANGRIG_FLUTTER_BRIDGE_H_
#define RUNNER_LANGRIG_FLUTTER_BRIDGE_H_

#include <dxgi.h>
#include <windows.h>

#include <flutter/binary_messenger.h>
#include <flutter/texture_registrar.h>

#include <cstdint>
#include <memory>

// Bridges our pure C++20 Direct3D 11 LangRigEngine + VtsUdpTracker directly
// into Flutter Windows via zero-copy DXGI shared GPU surface textures and a
// MethodChannel ("qitide/langrig").
class LangRigFlutterBridge {
 public:
  LangRigFlutterBridge(HWND hwnd,
                       flutter::BinaryMessenger* messenger,
                       flutter::TextureRegistrar* texture_registrar,
                       IDXGIAdapter* preferred_adapter = nullptr);
  ~LangRigFlutterBridge();

  LangRigFlutterBridge(const LangRigFlutterBridge&) = delete;
  LangRigFlutterBridge& operator=(const LangRigFlutterBridge&) = delete;

  // Called on a 60Hz Win32 UI timer to poll hot-reload, step VTS/physics,
  // render the D3D11 frame into the back DXGI shared surface, and notify
  // Flutter's rasterizer via MarkTextureFrameAvailable.
  void TickFrame();

  // Unregisters the Flutter texture and shuts down VTS / D3D11 cleanly.
  void Shutdown();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

#endif  // RUNNER_LANGRIG_FLUTTER_BRIDGE_H_
