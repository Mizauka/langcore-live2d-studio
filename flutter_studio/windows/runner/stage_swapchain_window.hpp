#pragma once

#include <d3d11.h>
#include <dxgi1_2.h>
#include <windows.h>
#include <wrl/client.h>

#include <atomic>
#include <cstdint>

namespace qitide {

// Native Win32 WS_CHILD Direct3D 11 FLIP_DISCARD SwapChain docked directly over
// Flutter's StageViewport rectangle.
//
// Why this exists:
// - Bypasses Flutter's Skia->GLES->ANGLE->eglSwapBuffers compositor completely during
//   normal 60/120/144/240 FPS playback, dropping flutter_windows.dll CPU to 0.00%.
// - Returns HTTRANSPARENT from WM_NCHITTEST so all mouse hover, drag, wheel zoom,
//   and double-tap gestures pass seamlessly straight through to Flutter's StageViewport.
// - Hides cleanly on demand (Ctrl+K command palette, dialogs, toasts, UI screenshots)
//   so Flutter's Texture fallback can take over for 100% seamless overlay composition.
class StageSwapChainWindow {
 public:
  StageSwapChainWindow() = default;
  ~StageSwapChainWindow();

  StageSwapChainWindow(const StageSwapChainWindow&) = delete;
  StageSwapChainWindow& operator=(const StageSwapChainWindow&) = delete;

  // UI-thread only: creates the child HWND and FLIP_DISCARD swap chain (caller holds engine_mutex).
  bool EnsureCreated(HWND parent_hwnd,
                     HWND flutter_view_hwnd,
                     ID3D11Device* device,
                     int x,
                     int y,
                     uint32_t width,
                     uint32_t height);

  // UI-thread only: updates child HWND bounds/visibility (x,y in flutter_view_hwnd client px).
  // Does NOT touch D3D11 directly — desired_w_/desired_h_ are applied under engine_mutex in PrepareTarget().
  void SetGeometry(int x, int y, uint32_t width, uint32_t height, bool visible);

  // UI-thread only: hides immediately without destroying the swap chain.
  void Hide();

  // UI-thread only (caller must hold engine_mutex or have stopped render thread).
  void Destroy();

  // Safe from render thread (under engine_mutex).
  bool IsActive() const {
    return hwnd_ != nullptr && swap_chain_ != nullptr && visible_.load(std::memory_order_acquire);
  }
  bool IsCreated() const { return hwnd_ != nullptr && swap_chain_ != nullptr; }
  uint32_t DesiredWidth() const { return desired_w_.load(std::memory_order_acquire); }
  uint32_t DesiredHeight() const { return desired_h_.load(std::memory_order_acquire); }

  // Render-thread (under engine_mutex): resizes swap chain backbuffer if needed and returns RTV.
  bool PrepareTarget(ID3D11Device* device,
                     ID3D11DeviceContext* context,
                     ID3D11RenderTargetView*& out_rtv,
                     uint32_t& out_w,
                     uint32_t& out_h);

  // Render-thread (under engine_mutex): non-blocking FLIP_DISCARD mailbox present (~0.03ms CPU).
  void Present();

  uint64_t GetAllocatedVramBytes() const {
    if (!swap_chain_) return 0ull;
    return 2ull * static_cast<uint64_t>(cur_w_) * static_cast<uint64_t>(cur_h_) * 4ull;
  }

  static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

 private:
  bool RebuildBackBuffer(ID3D11Device* device);

  HWND parent_hwnd_ = nullptr;
  HWND flutter_view_hwnd_ = nullptr;
  HWND hwnd_ = nullptr;

  Microsoft::WRL::ComPtr<IDXGISwapChain1> swap_chain_;
  Microsoft::WRL::ComPtr<ID3D11Texture2D> back_buffer_;
  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;

  uint32_t cur_w_ = 0;
  uint32_t cur_h_ = 0;
  std::atomic<uint32_t> desired_w_{0};
  std::atomic<uint32_t> desired_h_{0};
  std::atomic<bool> visible_{false};
  int last_x_ = -99999;
  int last_y_ = -99999;
  uint32_t last_win_w_ = 0;
  uint32_t last_win_h_ = 0;
  bool last_win_vis_ = false;
};

}  // namespace qitide
