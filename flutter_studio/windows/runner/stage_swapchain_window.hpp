#pragma once

#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_2.h>
#include <windows.h>
#include <wrl/client.h>

#include <atomic>
#include <cstdint>
#include <mutex>

namespace qitide {

// Native DirectComposition (IDCompositionDevice + CreateSwapChainForComposition)
// Direct3D 11 FLIP_DISCARD visual docked atomically inside parent_hwnd's DWM visual tree.
//
// Why DirectComposition instead of a WS_CHILD CreateSwapChainForHwnd window:
// - ZERO child HWND: moves atomically with parent_hwnd inside DWM during window drag
//   (eliminating whole-desktop MPO/G-SYNC flicker and 3ms+ Present() drag stalls).
// - 100% input-transparent by design (no HWND -> mouse hover/drag/wheel hits Flutter directly).
// - Triple-buffered FLIP_DISCARD (BufferCount=3) submits straight to DWM (~0.03ms CPU)
//   while keeping Flutter's Raster thread (flutter_windows.dll) at 0.00% CPU.
// - Instant atomic hide/show via SetContent(nullptr/swap_chain) + Commit() whenever
//   modals, toasts, command palette, or UI screenshots need Flutter Texture fallback.
class StageSwapChainWindow {
 public:
  StageSwapChainWindow() = default;
  ~StageSwapChainWindow();

  StageSwapChainWindow(const StageSwapChainWindow&) = delete;
  StageSwapChainWindow& operator=(const StageSwapChainWindow&) = delete;

  // UI-thread only: creates DirectComposition visual tree + triple-buffered swap chain.
  bool EnsureCreated(HWND parent_hwnd,
                     HWND flutter_view_hwnd,
                     ID3D11Device* device,
                     int x,
                     int y,
                     uint32_t width,
                     uint32_t height);

  // Updates desired target dimensions without committing visual visibility yet (used to
  // render the very first frame before SetContent(swap_chain) + Commit for zero black flash).
  void SetPendingSize(uint32_t width, uint32_t height);

  // UI-thread only: updates DComp visual offset, clip rect, and visibility atomically via Commit().
  void SetGeometry(int x, int y, uint32_t width, uint32_t height, bool visible);

  // UI-thread only: hides immediately via SetContent(nullptr) + Commit() without destroying swap chain.
  void Hide();

  // UI-thread only (caller must hold engine_mutex or have stopped render thread).
  void Destroy();

  // Render-thread or UI-thread: sets internal swapchain resolution scale (0.5..1.0);
  // DirectComposition hardware-scales back to exact display rect with zero shader cost!
  void SetRenderScale(float scale);
  float RenderScale() const { return render_scale_.load(std::memory_order_acquire); }

  // Safe from render thread (under engine_mutex).
  bool IsActive() const {
    return dcomp_device_ != nullptr && swap_chain_ != nullptr &&
           visible_.load(std::memory_order_acquire);
  }
  bool IsCreated() const { return dcomp_device_ != nullptr && swap_chain_ != nullptr; }
  uint32_t DesiredWidth() const { return desired_w_.load(std::memory_order_acquire); }
  uint32_t DesiredHeight() const { return desired_h_.load(std::memory_order_acquire); }

  // Render-thread (under engine_mutex): resizes swap chain backbuffer if needed and returns RTV.
  // When allow_hidden=true, prepares target even before SetGeometry(..., true) shows the visual.
  bool PrepareTarget(ID3D11Device* device,
                     ID3D11DeviceContext* context,
                     ID3D11RenderTargetView*& out_rtv,
                     uint32_t& out_w,
                     uint32_t& out_h,
                     bool allow_hidden = false);

  // Render-thread (under engine_mutex): non-blocking triple-buffered FLIP_DISCARD present.
  void Present();

  uint64_t GetAllocatedVramBytes() const {
    if (!swap_chain_) return 0ull;
    return 3ull * static_cast<uint64_t>(cur_w_) * static_cast<uint64_t>(cur_h_) * 4ull;
  }

 private:
  bool RebuildBackBuffer(ID3D11Device* device);

  HWND parent_hwnd_ = nullptr;
  HWND flutter_view_hwnd_ = nullptr;

  std::mutex dcomp_mutex_;
  Microsoft::WRL::ComPtr<IDCompositionDevice> dcomp_device_;
  Microsoft::WRL::ComPtr<IDCompositionTarget> dcomp_target_;
  Microsoft::WRL::ComPtr<IDCompositionVisual> root_visual_;
  Microsoft::WRL::ComPtr<IDCompositionVisual> stage_visual_;

  Microsoft::WRL::ComPtr<IDXGISwapChain1> swap_chain_;
  Microsoft::WRL::ComPtr<ID3D11Texture2D> back_buffer_;
  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;

  uint32_t cur_w_ = 0;
  uint32_t cur_h_ = 0;
  std::atomic<uint32_t> desired_w_{0};
  std::atomic<uint32_t> desired_h_{0};
  std::atomic<float> render_scale_{1.0f};
  std::atomic<bool> visible_{false};
  int last_x_ = -99999;
  int last_y_ = -99999;
  uint32_t last_win_w_ = 0;
  uint32_t last_win_h_ = 0;
  uint32_t last_buf_w_ = 0;
  uint32_t last_buf_h_ = 0;
  bool last_win_vis_ = false;
};

}  // namespace qitide
