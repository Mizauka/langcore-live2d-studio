#include "stage_swapchain_window.hpp"

#include <algorithm>
#include <cmath>

namespace qitide {

namespace {

using DCompositionCreateDeviceFn = HRESULT(WINAPI*)(IDXGIDevice*, REFIID, void**);

DCompositionCreateDeviceFn LoadDCompositionCreateDevice() {
  static DCompositionCreateDeviceFn fn = []() -> DCompositionCreateDeviceFn {
    HMODULE mod = ::LoadLibraryW(L"dcomp.dll");
    if (!mod) return nullptr;
    return reinterpret_cast<DCompositionCreateDeviceFn>(
        ::GetProcAddress(mod, "DCompositionCreateDevice"));
  }();
  return fn;
}

}  // namespace

StageSwapChainWindow::~StageSwapChainWindow() { Destroy(); }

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

  if (dcomp_device_ && swap_chain_) {
    return true;
  }

  auto create_dcomp = LoadDCompositionCreateDevice();
  if (!create_dcomp) return false;

  Microsoft::WRL::ComPtr<IDXGIDevice> dxgi_device;
  if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi_device))) || !dxgi_device) {
    return false;
  }
  Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
  if (FAILED(dxgi_device->GetAdapter(&adapter)) || !adapter) {
    return false;
  }
  Microsoft::WRL::ComPtr<IDXGIFactory2> factory;
  if (FAILED(adapter->GetParent(IID_PPV_ARGS(&factory))) || !factory) {
    return false;
  }

  parent_hwnd_ = parent_hwnd;
  flutter_view_hwnd_ = flutter_view_hwnd;

  DXGI_SWAP_CHAIN_DESC1 desc = {};
  desc.Width = width;
  desc.Height = height;
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.Stereo = FALSE;
  desc.SampleDesc.Count = 1;
  desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  desc.BufferCount = 3;  // Triple-buffered FLIP_DISCARD eliminates drag-time Present() stalls
  desc.Scaling = DXGI_SCALING_STRETCH;
  desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
  desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;

  HRESULT hr = factory->CreateSwapChainForComposition(device, &desc, nullptr, &swap_chain_);
  if (FAILED(hr) || !swap_chain_) {
    Destroy();
    return false;
  }

  if (!RebuildBackBuffer(device)) {
    Destroy();
    return false;
  }

  {
    std::lock_guard<std::mutex> lock(dcomp_mutex_);
    hr = create_dcomp(dxgi_device.Get(), IID_PPV_ARGS(&dcomp_device_));
    if (FAILED(hr) || !dcomp_device_) {
      Destroy();
      return false;
    }

    // Attach topmost=TRUE target to parent_hwnd so the stage visual composites atomically
    // inside parent_hwnd's DWM tree ABOVE FLUTTERVIEW with zero child HWND or MPO thrashing!
    hr = dcomp_device_->CreateTargetForHwnd(parent_hwnd_, TRUE, &dcomp_target_);
    if (FAILED(hr) || !dcomp_target_) {
      Destroy();
      return false;
    }

    hr = dcomp_device_->CreateVisual(&root_visual_);
    if (FAILED(hr) || !root_visual_) {
      Destroy();
      return false;
    }

    hr = dcomp_device_->CreateVisual(&stage_visual_);
    if (FAILED(hr) || !stage_visual_) {
      Destroy();
      return false;
    }

    POINT pt = {x, y};
    if (flutter_view_hwnd_ && ::IsWindow(flutter_view_hwnd_)) {
      ::MapWindowPoints(flutter_view_hwnd_, parent_hwnd_, &pt, 1);
    }

    stage_visual_->SetOffsetX(static_cast<float>(pt.x));
    stage_visual_->SetOffsetY(static_cast<float>(pt.y));
    const D2D_RECT_F clip = {0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height)};
    stage_visual_->SetClip(clip);
    stage_visual_->SetContent(nullptr);  // Hidden until first frame is rendered

    root_visual_->AddVisual(stage_visual_.Get(), FALSE, nullptr);
    dcomp_target_->SetRoot(root_visual_.Get());
    dcomp_device_->Commit();

    last_x_ = pt.x;
    last_y_ = pt.y;
    last_win_w_ = width;
    last_win_h_ = height;
    last_buf_w_ = width;
    last_buf_h_ = height;
    last_win_vis_ = false;
  }

  cur_w_ = width;
  cur_h_ = height;
  desired_w_.store(width, std::memory_order_release);
  desired_h_.store(height, std::memory_order_release);
  visible_.store(false, std::memory_order_release);
  return true;
}

void StageSwapChainWindow::SetRenderScale(float scale) {
  render_scale_.store(std::clamp(scale, 0.5f, 1.0f), std::memory_order_release);
}

void StageSwapChainWindow::SetPendingSize(uint32_t width, uint32_t height) {
  desired_w_.store(std::clamp(width, 64u, 4096u), std::memory_order_release);
  desired_h_.store(std::clamp(height, 64u, 4096u), std::memory_order_release);
}

void StageSwapChainWindow::SetGeometry(int x, int y, uint32_t width, uint32_t height, bool visible) {
  if (!dcomp_device_ || !stage_visual_ || !swap_chain_) return;
  width = std::clamp(width, 64u, 4096u);
  height = std::clamp(height, 64u, 4096u);

  POINT pt = {x, y};
  if (flutter_view_hwnd_ && ::IsWindow(flutter_view_hwnd_)) {
    ::MapWindowPoints(flutter_view_hwnd_, parent_hwnd_, &pt, 1);
  }

  desired_w_.store(width, std::memory_order_release);
  desired_h_.store(height, std::memory_order_release);
  visible_.store(visible, std::memory_order_release);

  std::lock_guard<std::mutex> lock(dcomp_mutex_);
  const bool pos_changed = (pt.x != last_x_ || pt.y != last_y_);
  const bool size_changed = (width != last_win_w_ || height != last_win_h_);
  const bool vis_changed = (visible != last_win_vis_);
  if (pos_changed || size_changed || vis_changed) {
    if (pos_changed) {
      stage_visual_->SetOffsetX(static_cast<float>(pt.x));
      stage_visual_->SetOffsetY(static_cast<float>(pt.y));
    }
    if (size_changed) {
      const uint32_t bw = last_buf_w_ > 0 ? last_buf_w_ : width;
      const uint32_t bh = last_buf_h_ > 0 ? last_buf_h_ : height;
      const D2D_RECT_F clip = {0.0f, 0.0f, static_cast<float>(bw), static_cast<float>(bh)};
      stage_visual_->SetClip(clip);
      D2D_MATRIX_3X2_F mat = {};
      mat._11 = static_cast<float>(width) / static_cast<float>(std::max(1u, bw));
      mat._22 = static_cast<float>(height) / static_cast<float>(std::max(1u, bh));
      stage_visual_->SetTransform(mat);
    }
    if (vis_changed) {
      stage_visual_->SetContent(visible ? swap_chain_.Get() : nullptr);
    }
    dcomp_device_->Commit();
    last_x_ = pt.x;
    last_y_ = pt.y;
    last_win_w_ = width;
    last_win_h_ = height;
    last_win_vis_ = visible;
  }
}

void StageSwapChainWindow::Hide() {
  visible_.store(false, std::memory_order_release);
  std::lock_guard<std::mutex> lock(dcomp_mutex_);
  if (dcomp_device_ && stage_visual_ && last_win_vis_) {
    stage_visual_->SetContent(nullptr);
    dcomp_device_->Commit();
    last_win_vis_ = false;
  }
}

bool StageSwapChainWindow::PrepareTarget(ID3D11Device* device,
                                         ID3D11DeviceContext* context,
                                         ID3D11RenderTargetView*& out_rtv,
                                         uint32_t& out_w,
                                         uint32_t& out_h,
                                         bool allow_hidden) {
  out_rtv = nullptr;
  out_w = 0;
  out_h = 0;
  if (!device || !context || !swap_chain_) return false;
  if (!allow_hidden && !visible_.load(std::memory_order_acquire)) return false;

  const uint32_t disp_w = desired_w_.load(std::memory_order_acquire);
  const uint32_t disp_h = desired_h_.load(std::memory_order_acquire);
  if (disp_w == 0 || disp_h == 0) return false;
  const float scale = std::clamp(render_scale_.load(std::memory_order_acquire), 0.5f, 1.0f);
  const uint32_t want_w = std::clamp(static_cast<uint32_t>(std::lround(disp_w * scale)), 64u, 4096u);
  const uint32_t want_h = std::clamp(static_cast<uint32_t>(std::lround(disp_h * scale)), 64u, 4096u);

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

    std::lock_guard<std::mutex> lock(dcomp_mutex_);
    if (dcomp_device_ && stage_visual_) {
      const uint32_t tw = last_win_w_ > 0 ? last_win_w_ : disp_w;
      const uint32_t th = last_win_h_ > 0 ? last_win_h_ : disp_h;
      const D2D_RECT_F clip = {0.0f, 0.0f, static_cast<float>(cur_w_), static_cast<float>(cur_h_)};
      stage_visual_->SetClip(clip);
      D2D_MATRIX_3X2_F mat = {};
      mat._11 = static_cast<float>(tw) / static_cast<float>(std::max(1u, cur_w_));
      mat._22 = static_cast<float>(th) / static_cast<float>(std::max(1u, cur_h_));
      stage_visual_->SetTransform(mat);
      dcomp_device_->Commit();
      last_buf_w_ = cur_w_;
      last_buf_h_ = cur_h_;
    }
  }

  out_rtv = rtv_.Get();
  out_w = cur_w_;
  out_h = cur_h_;
  return out_rtv != nullptr;
}

void StageSwapChainWindow::Present() {
  if (!swap_chain_) return;
  // Non-blocking DO_NOT_WAIT prevents DWM occlusion behind a fullscreen/borderless 3D game
  // from stalling RenderLoop and choking OBS Spout2 output!
  swap_chain_->Present(0, DXGI_PRESENT_DO_NOT_WAIT);
}

void StageSwapChainWindow::Destroy() {
  visible_.store(false, std::memory_order_release);
  {
    std::lock_guard<std::mutex> lock(dcomp_mutex_);
    if (stage_visual_) {
      stage_visual_->SetContent(nullptr);
    }
    if (dcomp_target_) {
      dcomp_target_->SetRoot(nullptr);
    }
    if (dcomp_device_) {
      dcomp_device_->Commit();
    }
    stage_visual_.Reset();
    root_visual_.Reset();
    dcomp_target_.Reset();
    dcomp_device_.Reset();
    last_win_vis_ = false;
  }
  rtv_.Reset();
  back_buffer_.Reset();
  swap_chain_.Reset();
  cur_w_ = 0;
  cur_h_ = 0;
}

}  // namespace qitide
