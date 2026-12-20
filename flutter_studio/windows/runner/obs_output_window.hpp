#ifndef RUNNER_OBS_OUTPUT_WINDOW_H_
#define RUNNER_OBS_OUTPUT_WINDOW_H_

#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_2.h>
#include <windows.h>
#include <wrl/client.h>

#include <cstdint>
#include <functional>
#include <mutex>

namespace qitide {

// Dedicated frameless Direct3D 11 Clean-Feed output window ("QiTide OBS Output")
// designed for OBS Game Capture, Window Capture (WGC), and Desktop Pet overlay:
//   - Transparent mode uses DirectComposition (DXGI_ALPHA_MODE_PREMULTIPLIED)
//     for true per-pixel alpha transparency on Windows 10/11.
//   - Opaque / Chroma mode uses DXGI SwapChainForHwnd (ideal for OBS Game Capture
//     and Chroma Key Green #00B140 / Blue #0047BB).
//   - Present(0, 0) runs non-blocking so the main high-FPS render thread never stalls.
class ObsOutputWindow {
 public:
  ObsOutputWindow() = default;
  ~ObsOutputWindow();

  ObsOutputWindow(const ObsOutputWindow&) = delete;
  ObsOutputWindow& operator=(const ObsOutputWindow&) = delete;

  // UI-thread methods
  void SetOnClosedCallback(std::function<void()> cb) { on_closed_ = std::move(cb); }
  bool Open(ID3D11Device* device,
            uint32_t width,
            uint32_t height,
            bool transparent,
            bool always_on_top,
            bool click_through);
  bool UpdateConfig(ID3D11Device* device,
                    uint32_t width,
                    uint32_t height,
                    bool transparent,
                    bool always_on_top,
                    bool click_through);
  void Close();

  bool IsOpen() const { return hwnd_ != nullptr; }
  bool IsTransparent() const { return transparent_; }
  uint32_t Width() const { return width_; }
  uint32_t Height() const { return height_; }
  HWND Handle() const { return hwnd_; }

  // Render-thread presentation:
  // Executes `render_fn(rtv, backbuffer_tex, w, h)` under lock and calls Present(0, 0).
  bool RenderAndPresent(
      const std::function<void(ID3D11RenderTargetView*,
                               ID3D11Texture2D*,
                               uint32_t,
                               uint32_t)>& render_fn);

  static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

 private:
  bool CreateSwapChainLocked(ID3D11Device* device,
                             uint32_t width,
                             uint32_t height,
                             bool transparent);
  bool RebuildBackBufferLocked(ID3D11Device* device);
  void ApplyWindowFlagsLocked();
  void DestroyResourcesLocked();

  mutable std::mutex mutex_;
  HWND hwnd_ = nullptr;
  uint32_t width_ = 1080;
  uint32_t height_ = 1080;
  bool transparent_ = true;
  bool always_on_top_ = false;
  bool click_through_ = false;
  bool closing_internally_ = false;

  Microsoft::WRL::ComPtr<IDXGISwapChain1> swap_chain_;
  Microsoft::WRL::ComPtr<ID3D11Texture2D> back_buffer_;
  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;
  Microsoft::WRL::ComPtr<IDCompositionDevice> dcomp_device_;
  Microsoft::WRL::ComPtr<IDCompositionTarget> dcomp_target_;
  Microsoft::WRL::ComPtr<IDCompositionVisual> dcomp_visual_;

  std::function<void()> on_closed_;
};

}  // namespace qitide

#endif  // RUNNER_OBS_OUTPUT_WINDOW_H_
