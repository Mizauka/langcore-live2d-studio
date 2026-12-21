#include "stage_swapchain_window.hpp"

#include <algorithm>

namespace qitide {

namespace {

constexpr wchar_t kStageWndClass[] = L"QITIDE_NATIVE_D3D11_STAGE";

bool EnsureStageClassRegistered() {
  static bool registered = false;
  if (registered) return true;

  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.style = 0;
  wc.lpfnWndProc = &StageSwapChainWindow::WndProc;
  wc.hInstance = ::GetModuleHandleW(nullptr);
  wc.hCursor = nullptr;
  wc.hbrBackground = nullptr;
  wc.lpszClassName = kStageWndClass;
  if (::RegisterClassExW(&wc) || ::GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
    registered = true;
    return true;
  }
  return false;
}

}  // namespace

StageSwapChainWindow::~StageSwapChainWindow() { Destroy(); }

LRESULT CALLBACK StageSwapChainWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_NCHITTEST:
      // Pass ALL mouse hover, drag, scroll wheel, and click events straight through to Flutter!
      return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATE;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps = {};
      ::BeginPaint(hwnd, &ps);
      ::EndPaint(hwnd, &ps);
      return 0;
    }
    default:
      break;
  }
  return ::DefWindowProcW(hwnd, msg, wp, lp);
}

bool StageSwapChainWindow::RebuildBackBuffer(ID3D11Device* device) {
  rtv_.Reset();
  back_buffer_.Reset();
  if (!swap_chain_ || !device) return false;
  if (FAILED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&back_buffer_))) || !back_buffer_) {
    return false;
  }
  if (FAILED(device->CreateRenderTargetView(back_buffer_.Get(), nullptr, &rtv_)) || !rtv_) {
    back_buffer_.Reset();
    return false;
  }
  return true;
}

bool StageSwapChainWindow::EnsureCreated(HWND parent_hwnd,
                                         HWND flutter_view_hwnd,
                                         ID3D11Device* device,
                                         int x,
                                         int y,
                                         uint32_t width,
                                         uint32_t height) {
  if (!parent_hwnd || !device) return false;
  width = std::clamp(width, 64u, 4096u);
  height = std::clamp(height, 64u, 4096u);

  if (hwnd_ && swap_chain_) {
    return true;
  }

  if (!EnsureStageClassRegistered()) return false;

  parent_hwnd_ = parent_hwnd;
  flutter_view_hwnd_ = flutter_view_hwnd;

  // Ensure Flutter's ANGLE child HWND clips sibling child windows so it never overdraws the stage.
  if (flutter_view_hwnd_ && ::IsWindow(flutter_view_hwnd_)) {
    const LONG_PTR fv_style = ::GetWindowLongPtrW(flutter_view_hwnd_, GWL_STYLE);
    if ((fv_style & WS_CLIPSIBLINGS) == 0) {
      ::SetWindowLongPtrW(flutter_view_hwnd_, GWL_STYLE, fv_style | WS_CLIPSIBLINGS);
    }
  }

  POINT pt = {x, y};
  if (flutter_view_hwnd_ && ::IsWindow(flutter_view_hwnd_)) {
    ::MapWindowPoints(flutter_view_hwnd_, parent_hwnd_, &pt, 1);
  }

  hwnd_ = ::CreateWindowExW(
      WS_EX_TRANSPARENT | WS_EX_NOPARENTNOTIFY | WS_EX_NOACTIVATE,
      kStageWndClass,
      L"",
      WS_CHILD | WS_CLIPSIBLINGS,
      pt.x,
      pt.y,
      static_cast<int>(width),
      static_cast<int>(height),
      parent_hwnd_,
      nullptr,
      ::GetModuleHandleW(nullptr),
      nullptr);
  if (!hwnd_) return false;

  Microsoft::WRL::ComPtr<IDXGIDevice> dxgi_device;
  if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi_device))) || !dxgi_device) {
    Destroy();
    return false;
  }
  Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
  if (FAILED(dxgi_device->GetAdapter(&adapter)) || !adapter) {
    Destroy();
    return false;
  }
  Microsoft::WRL::ComPtr<IDXGIFactory2> factory;
  if (FAILED(adapter->GetParent(IID_PPV_ARGS(&factory))) || !factory) {
    Destroy();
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
  desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
  desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

  HRESULT hr = factory->CreateSwapChainForHwnd(
      device, hwnd_, &desc, nullptr, nullptr, &swap_chain_);
  if (FAILED(hr) || !swap_chain_) {
    desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    hr = factory->CreateSwapChainForHwnd(
        device, hwnd_, &desc, nullptr, nullptr, &swap_chain_);
    if (FAILED(hr) || !swap_chain_) {
      Destroy();
      return false;
    }
  }
  factory->MakeWindowAssociation(hwnd_, DXGI_MWA_NO_ALT_ENTER);

  if (!RebuildBackBuffer(device)) {
    Destroy();
    return false;
  }

  cur_w_ = width;
  cur_h_ = height;
  desired_w_.store(width, std::memory_order_release);
  desired_h_.store(height, std::memory_order_release);
  last_x_ = pt.x;
  last_y_ = pt.y;
  last_win_w_ = width;
  last_win_h_ = height;
  last_win_vis_ = false;
  visible_.store(false, std::memory_order_release);
  return true;
}

void StageSwapChainWindow::SetGeometry(int x, int y, uint32_t width, uint32_t height, bool visible) {
  if (!hwnd_ || !::IsWindow(hwnd_)) return;
  width = std::clamp(width, 64u, 4096u);
  height = std::clamp(height, 64u, 4096u);

  POINT pt = {x, y};
  if (flutter_view_hwnd_ && ::IsWindow(flutter_view_hwnd_)) {
    ::MapWindowPoints(flutter_view_hwnd_, parent_hwnd_, &pt, 1);
  }

  desired_w_.store(width, std::memory_order_release);
  desired_h_.store(height, std::memory_order_release);
  visible_.store(visible, std::memory_order_release);

  const bool pos_changed = (pt.x != last_x_ || pt.y != last_y_ || width != last_win_w_ || height != last_win_h_);
  const bool vis_changed = (visible != last_win_vis_);
  if (pos_changed || vis_changed) {
    UINT flags = SWP_NOACTIVATE | SWP_NOCOPYBITS;
    if (!pos_changed) flags |= SWP_NOMOVE | SWP_NOSIZE;
    flags |= visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW;
    ::SetWindowPos(hwnd_, HWND_TOP, pt.x, pt.y, static_cast<int>(width), static_cast<int>(height), flags);
    last_x_ = pt.x;
    last_y_ = pt.y;
    last_win_w_ = width;
    last_win_h_ = height;
    last_win_vis_ = visible;
  }
}

void StageSwapChainWindow::Hide() {
  visible_.store(false, std::memory_order_release);
  if (hwnd_ && ::IsWindow(hwnd_) && last_win_vis_) {
    ::ShowWindow(hwnd_, SW_HIDE);
    last_win_vis_ = false;
  }
}

bool StageSwapChainWindow::PrepareTarget(ID3D11Device* device,
                                         ID3D11DeviceContext* context,
                                         ID3D11RenderTargetView*& out_rtv,
                                         uint32_t& out_w,
                                         uint32_t& out_h) {
  out_rtv = nullptr;
  out_w = 0;
  out_h = 0;
  if (!device || !context || !swap_chain_ || !visible_.load(std::memory_order_acquire)) {
    return false;
  }

  const uint32_t want_w = desired_w_.load(std::memory_order_acquire);
  const uint32_t want_h = desired_h_.load(std::memory_order_acquire);
  if (want_w == 0 || want_h == 0) return false;

  if (want_w != cur_w_ || want_h != cur_h_ || !rtv_) {
    ID3D11RenderTargetView* null_rtv = nullptr;
    context->OMSetRenderTargets(1, &null_rtv, nullptr);
    rtv_.Reset();
    back_buffer_.Reset();
    const HRESULT hr = swap_chain_->ResizeBuffers(0, want_w, want_h, DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr) || !RebuildBackBuffer(device)) {
      return false;
    }
    cur_w_ = want_w;
    cur_h_ = want_h;
  }

  out_rtv = rtv_.Get();
  out_w = cur_w_;
  out_h = cur_h_;
  return out_rtv != nullptr;
}

void StageSwapChainWindow::Present() {
  if (!swap_chain_) return;
  swap_chain_->Present(0, 0);
}

void StageSwapChainWindow::Destroy() {
  visible_.store(false, std::memory_order_release);
  rtv_.Reset();
  back_buffer_.Reset();
  swap_chain_.Reset();
  if (hwnd_) {
    if (::IsWindow(hwnd_)) {
      ::DestroyWindow(hwnd_);
    }
    hwnd_ = nullptr;
  }
  cur_w_ = 0;
  cur_h_ = 0;
  last_win_vis_ = false;
}

}  // namespace qitide
