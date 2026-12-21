#ifndef RUNNER_LANGRIG_FLUTTER_BRIDGE_H_
#define RUNNER_LANGRIG_FLUTTER_BRIDGE_H_

#include <dxgi.h>
#include <windows.h>

#include <flutter/binary_messenger.h>
#include <flutter/texture_registrar.h>

#include <cstdint>
#include <memory>

// Custom Win32 message posted from the dedicated C++20 render thread to deliver
// MethodChannel events (onStatus / onHotReload / onVtsHotkey) safely on the UI thread.
constexpr UINT kWmAppLangRigEvents = WM_APP + 0x41;

// Bridges our pure C++20 Direct3D 11 LangRigEngine + VtsUdpTracker + Spout2 +
// OBS Clean-Feed Output Window directly into Flutter Windows via triple-buffered
// zero-copy DXGI shared GPU surface textures and MethodChannel ("qitide/langrig").
class LangRigFlutterBridge {
 public:
  LangRigFlutterBridge(HWND hwnd,
                       HWND flutter_view_hwnd,
                       flutter::BinaryMessenger* messenger,
                       flutter::TextureRegistrar* texture_registrar,
                       IDXGIAdapter* preferred_adapter = nullptr);
  ~LangRigFlutterBridge();

  LangRigFlutterBridge(const LangRigFlutterBridge&) = delete;
  LangRigFlutterBridge& operator=(const LangRigFlutterBridge&) = delete;

  // Drains queued render-thread events onto the Flutter UI MethodChannel.
  // Must be called on the UI thread when receiving kWmAppLangRigEvents.
  void FlushUiEvents();

  // Stops the render thread, closes Spout2 & OBS window, unregisters the
  // Flutter texture, and shuts down VTS / D3D11 cleanly.
  void Shutdown();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

#endif  // RUNNER_LANGRIG_FLUTTER_BRIDGE_H_
