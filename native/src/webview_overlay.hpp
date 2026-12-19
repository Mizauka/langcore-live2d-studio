#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dcomp.h>
#include <wrl/client.h>

#include <filesystem>
#include <functional>
#include <string>

#include <WebView2.h>

namespace qitide {

class WebViewOverlay {
 public:
  using MessageHandler = std::function<void(const std::string& jsonUtf8)>;

  WebViewOverlay() = default;
  ~WebViewOverlay();

  bool Initialize(
      HWND hwnd,
      IDCompositionVisual* targetVisual,
      IDCompositionDevice* dcompDevice,
      const std::filesystem::path& uiDistDir,
      const std::wstring& devUrlOverride,
      MessageHandler onMessage);

  void Shutdown();
  void Resize(int width, int height);
  bool IsReady() const { return ready_; }

  /** Posts a UTF-8 JSON object directly to `window.chrome.webview` in the React UI. */
  void PostJsonMessage(const std::string& jsonUtf8);

  /** Forwards Win32 mouse/wheel/cursor messages into the composition WebView2 instance. */
  bool HandleWindowMessage(UINT msg, WPARAM wParam, LPARAM lParam, LRESULT* outResult);

 private:
  HWND hwnd_ = nullptr;
  Microsoft::WRL::ComPtr<IDCompositionVisual> targetVisual_;
  Microsoft::WRL::ComPtr<IDCompositionDevice> dcompDevice_;
  Microsoft::WRL::ComPtr<ICoreWebView2Environment> env_;
  Microsoft::WRL::ComPtr<ICoreWebView2CompositionController> compController_;
  Microsoft::WRL::ComPtr<ICoreWebView2Controller> controller_;
  Microsoft::WRL::ComPtr<ICoreWebView2> webview_;

  std::filesystem::path uiDistDir_;
  std::wstring devUrlOverride_;
  MessageHandler onMessage_;
  HCURSOR currentCursor_ = nullptr;
  bool trackingMouseLeave_ = false;
  bool ready_ = false;
};

}  // namespace qitide
