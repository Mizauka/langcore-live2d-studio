#include "obs_output_window.hpp"

#include <algorithm>

namespace qitide {

namespace {

constexpr wchar_t kObsWindowClassName[] = L"QITIDE_OBS_CLEAN_FEED_WND";
constexpr wchar_t kObsWindowTitle[] = L"QiTide OBS Output";

bool EnsureWindowClassRegistered() {
  static bool registered = false;
  if (registered) return true;

  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = &ObsOutputWindow::WndProc;
  wc.hInstance = ::GetModuleHandleW(nullptr);
  wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kObsWindowClassName;
  if (::RegisterClassExW(&wc) || ::GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
    registered = true;
    return true;
  }
  return false;
}

}  // namespace

ObsOutputWindow::~ObsOutputWindow() { Close(); }

LRESULT CALLBACK ObsOutputWindow::WndProc(HWND hwnd,
                                          UINT msg,
                                          WPARAM wp,
                                          LPARAM lp) {
  auto* self = reinterpret_cast<ObsOutputWindow*>(
      ::GetWindowLongPtrW(hwnd, GWLP_USERDATA));

  switch (msg) {
    case WM_NCCREATE: {
      auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
      ::SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
      return TRUE;
    }
    case WM_NCHITTEST: {
      if (self && self->click_through_) {
        return HTTRANSPARENT;
      }
      // Frameless drag anywhere on the clean-feed window
      return HTCAPTION;
    }
    case WM_KEYDOWN: {
      if (wp == VK_ESCAPE) {
        ::PostMessageW(hwnd, WM_CLOSE, 0, 0);
        return 0;
      }
      break;
    }
    case WM_CLOSE: {
      if (self && !self->closing_internally_) {
        auto cb = self->on_closed_;
        self->Close();
        if (cb) cb();
        return 0;
      }
      break;
    }
    case WM_ERASEBKGND:
      return 1;
    default:
      break;
  }
  return ::DefWindowProcW(hwnd, msg, wp, lp);
}

bool ObsOutputWindow::RebuildBackBufferLocked(ID3D11Device* device) {
  rtv_.Reset();
  back_buffer_.Reset();
  if (!swap_chain_ || !device) return false;
  if (FAILED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&back_buffer_))) ||
      !back_buffer_) {
    return false;
  }
  if (FAILED(device->CreateRenderTargetView(back_buffer_.Get(), nullptr, &rtv_)) ||
      !rtv_) {
    return false;
  }
  return true;
}

bool ObsOutputWindow::CreateSwapChainLocked(ID3D11Device* device,
                                            uint32_t width,
                                            uint32_t height,
                                            bool transparent) {
  if (!device || !hwnd_) return false;

  Microsoft::WRL::ComPtr<IDXGIDevice> dxgi_device;
  if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi_device))) || !dxgi_device) {
    return false;
  }
  Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
  if (FAILED(dxgi_device->GetAdapter(&adapter)) || !adapter) return false;

  Microsoft::WRL::ComPtr<IDXGIFactory2> factory;
  if (FAILED(adapter->GetParent(IID_PPV_ARGS(&factory))) || !factory) {
    return false;
  }

  DXGI_SWAP_CHAIN_DESC1 desc = {};
  desc.Width = width;
  desc.Height = height;
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.Stereo = FALSE;
  desc.SampleDesc.Count = 1;
  desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  desc.BufferCount = 2;
  desc.Scaling = DXGI_SCALING_STRETCH;

  if (transparent) {
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    if (FAILED(factory->CreateSwapChainForComposition(
            dxgi_device.Get(), &desc, nullptr, &swap_chain_)) ||
        !swap_chain_) {
      return false;
    }
    if (FAILED(::DCompositionCreateDevice(dxgi_device.Get(),
                                          IID_PPV_ARGS(&dcomp_device_))) ||
        !dcomp_device_) {
      return false;
    }
    if (FAILED(dcomp_device_->CreateTargetForHwnd(hwnd_, TRUE, &dcomp_target_)) ||
        !dcomp_target_) {
      return false;
    }
    if (FAILED(dcomp_device_->CreateVisual(&dcomp_visual_)) || !dcomp_visual_) {
      return false;
    }
    if (FAILED(dcomp_visual_->SetContent(swap_chain_.Get()))) return false;
    if (FAILED(dcomp_target_->SetRoot(dcomp_visual_.Get()))) return false;
    if (FAILED(dcomp_device_->Commit())) return false;
  } else {
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    HRESULT hr = factory->CreateSwapChainForHwnd(
        device, hwnd_, &desc, nullptr, nullptr, &swap_chain_);
    if (FAILED(hr) || !swap_chain_) {
      // Fallback for older D3D11 drivers without FLIP_DISCARD
      desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
      hr = factory->CreateSwapChainForHwnd(
          device, hwnd_, &desc, nullptr, nullptr, &swap_chain_);
      if (FAILED(hr) || !swap_chain_) return false;
    }
    factory->MakeWindowAssociation(hwnd_, DXGI_MWA_NO_ALT_ENTER);
  }

  return RebuildBackBufferLocked(device);
}

void ObsOutputWindow::ApplyWindowFlagsLocked() {
  if (!hwnd_) return;
  LONG_PTR ex = ::GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
  if (click_through_) {
    ex |= WS_EX_TRANSPARENT;
  } else {
    ex &= ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT);
  }
  ::SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);

  ::SetWindowPos(hwnd_,
                 always_on_top_ ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0,
                 static_cast<int>(width_), static_cast<int>(height_),
                 SWP_NOMOVE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void ObsOutputWindow::DestroyResourcesLocked() {
  rtv_.Reset();
  back_buffer_.Reset();
  if (dcomp_visual_) dcomp_visual_->SetContent(nullptr);
  if (dcomp_target_) dcomp_target_->SetRoot(nullptr);
  if (dcomp_device_) dcomp_device_->Commit();
  dcomp_visual_.Reset();
  dcomp_target_.Reset();
  dcomp_device_.Reset();
  swap_chain_.Reset();

  if (hwnd_) {
    closing_internally_ = true;
    ::DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    closing_internally_ = false;
  }
}

bool ObsOutputWindow::Open(ID3D11Device* device,
                           uint32_t width,
                           uint32_t height,
                           bool transparent,
                           bool always_on_top,
                           bool click_through) {
  if (!device || !EnsureWindowClassRegistered()) return false;
  width = std::clamp(width, 160u, 3840u);
  height = std::clamp(height, 160u, 2160u);

  std::lock_guard<std::mutex> lock(mutex_);
  DestroyResourcesLocked();

  width_ = width;
  height_ = height;
  transparent_ = transparent;
  always_on_top_ = always_on_top;
  click_through_ = click_through;

  DWORD ex_style = WS_EX_APPWINDOW;
  if (transparent_) ex_style |= WS_EX_NOREDIRECTIONBITMAP;
  if (always_on_top_) ex_style |= WS_EX_TOPMOST;
  if (click_through_) ex_style |= WS_EX_TRANSPARENT;

  // Position near right side of primary work area cleanly
  RECT wa = {0, 0, 1920, 1080};
  ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
  const int win_w = static_cast<int>(width_);
  const int win_h = static_cast<int>(height_);
  const int pos_x = std::max<int>(wa.left + 24, wa.right - win_w - 40);
  const int pos_y = std::max<int>(wa.top + 24, wa.top + (wa.bottom - wa.top - win_h) / 2);

  hwnd_ = ::CreateWindowExW(ex_style, kObsWindowClassName, kObsWindowTitle,
                            WS_POPUP, pos_x, pos_y, win_w, win_h, nullptr,
                            nullptr, ::GetModuleHandleW(nullptr), this);
  if (!hwnd_) return false;

  if (!CreateSwapChainLocked(device, width_, height_, transparent_)) {
    DestroyResourcesLocked();
    return false;
  }

  ::ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
  ::UpdateWindow(hwnd_);
  return true;
}

bool ObsOutputWindow::UpdateConfig(ID3D11Device* device,
                                   uint32_t width,
                                   uint32_t height,
                                   bool transparent,
                                   bool always_on_top,
                                   bool click_through) {
  if (!hwnd_) return false;
  width = std::clamp(width, 160u, 3840u);
  height = std::clamp(height, 160u, 2160u);

  // Switching between DirectComposition transparent mode and Hwnd opaque mode
  // requires recreating the window + swapchain cleanly.
  if (transparent != transparent_) {
    return Open(device, width, height, transparent, always_on_top, click_through);
  }

  std::lock_guard<std::mutex> lock(mutex_);
  if (!hwnd_ || !swap_chain_) return false;

  const bool resized = (width != width_ || height != height_);
  width_ = width;
  height_ = height;
  always_on_top_ = always_on_top;
  click_through_ = click_through;

  ApplyWindowFlagsLocked();
  if (resized) {
    rtv_.Reset();
    back_buffer_.Reset();
    const HRESULT hr = swap_chain_->ResizeBuffers(
        0, width_, height_, DXGI_FORMAT_B8G8R8A8_UNORM, 0);
    if (FAILED(hr) || !RebuildBackBufferLocked(device)) {
      return false;
    }
    if (dcomp_device_) {
      dcomp_device_->Commit();
    }
  }
  return true;
}

void ObsOutputWindow::Close() {
  std::lock_guard<std::mutex> lock(mutex_);
  DestroyResourcesLocked();
}

bool ObsOutputWindow::RenderAndPresent(
    const std::function<void(ID3D11RenderTargetView*,
                             ID3D11Texture2D*,
                             uint32_t,
                             uint32_t)>& render_fn) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!hwnd_ || !swap_chain_ || !rtv_ || !back_buffer_) return false;

  render_fn(rtv_.Get(), back_buffer_.Get(), width_, height_);
  const HRESULT hr = swap_chain_->Present(0, DXGI_PRESENT_DO_NOT_WAIT);
  return SUCCEEDED(hr) || hr == DXGI_ERROR_WAS_STILL_DRAWING;
}

}  // namespace qitide
