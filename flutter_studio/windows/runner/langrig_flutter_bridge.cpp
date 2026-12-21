#include "langrig_flutter_bridge.hpp"

#include <d3d11.h>
#include <dxgi1_4.h>
#include <flutter/encodable_value.h>
#include <flutter/method_channel.h>
#include <flutter/standard_method_codec.h>
#include <intrin.h>
#include <mmsystem.h>
#include <objbase.h>
#include <psapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <mutex>
#include <nlohmann/json.hpp>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "langrig_engine.hpp"
#include "obs_output_window.hpp"
#include "spout_sender.hpp"
#include "stage_swapchain_window.hpp"
#include "vts_udp_tracker.hpp"

namespace {

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
using nlohmann::json;

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

// Stage uses 1 private render backbuffer + 1 persistent DXGI shared surface (CopyResource).
// Keeping a SINGLE constant DXGI shared handle across frames ensures Flutter Windows'
// ExternalTextureD3d hits `handle == last_surface_handle_` on 100% of frames, eliminating
// per-frame eglDestroySurface / OpenSharedResource / eglBindTexImage CPU & driver storms!
constexpr int kStageSurfaceCount = 2;

fs::path GetExecutableDirectory() {
  wchar_t buf[MAX_PATH * 4] = {};
  const DWORD len = ::GetModuleFileNameW(nullptr, buf, ARRAYSIZE(buf));
  if (len == 0) return fs::current_path();
  return fs::path(buf).parent_path();
}

bool ParseHexColorRgb(const std::string& hex, float& r, float& g, float& b) {
  std::string s = hex;
  if (!s.empty() && s[0] == '#') s.erase(s.begin());
  if (s.size() != 6) return false;
  unsigned int v = 0;
  if (sscanf_s(s.c_str(), "%x", &v) != 1) return false;
  r = static_cast<float>((v >> 16) & 0xFF) / 255.0f;
  g = static_cast<float>((v >> 8) & 0xFF) / 255.0f;
  b = static_cast<float>(v & 0xFF) / 255.0f;
  return true;
}

void ApplyBackdropToView(const std::string& backdrop, langrig::ViewConfig& cfg) {
  if (backdrop == "transparent") {
    cfg.transparentBg = true;
    cfg.bgR = cfg.bgG = cfg.bgB = 0.0f;
    return;
  }
  cfg.transparentBg = false;
  if (backdrop == "chromaGreen") {
    ParseHexColorRgb("#00B140", cfg.bgR, cfg.bgG, cfg.bgB);
  } else if (backdrop == "chromaBlue") {
    ParseHexColorRgb("#0047BB", cfg.bgR, cfg.bgG, cfg.bgB);
  } else if (backdrop == "dark") {
    ParseHexColorRgb("#0E1526", cfg.bgR, cfg.bgG, cfg.bgB);
  } else if (!ParseHexColorRgb(backdrop, cfg.bgR, cfg.bgG, cfg.bgB)) {
    cfg.transparentBg = true;
    cfg.bgR = cfg.bgG = cfg.bgB = 0.0f;
  }
}

std::string GetMapString(const flutter::EncodableMap* m, const char* key,
                         const std::string& fallback = "") {
  if (!m) return fallback;
  auto it = m->find(flutter::EncodableValue(key));
  if (it == m->end()) return fallback;
  if (const auto* s = std::get_if<std::string>(&it->second)) return *s;
  return fallback;
}

bool GetMapBool(const flutter::EncodableMap* m, const char* key,
                bool fallback = false) {
  if (!m) return fallback;
  auto it = m->find(flutter::EncodableValue(key));
  if (it == m->end()) return fallback;
  if (const auto* b = std::get_if<bool>(&it->second)) return *b;
  return fallback;
}

int GetMapInt(const flutter::EncodableMap* m, const char* key,
              int fallback = 0) {
  if (!m) return fallback;
  auto it = m->find(flutter::EncodableValue(key));
  if (it == m->end()) return fallback;
  if (const auto* v32 = std::get_if<int32_t>(&it->second)) return *v32;
  if (const auto* v64 = std::get_if<int64_t>(&it->second))
    return static_cast<int>(*v64);
  if (const auto* d = std::get_if<double>(&it->second))
    return static_cast<int>(std::lround(*d));
  return fallback;
}

double GetMapDouble(const flutter::EncodableMap* m, const char* key,
                    double fallback = 0.0) {
  if (!m) return fallback;
  auto it = m->find(flutter::EncodableValue(key));
  if (it == m->end()) return fallback;
  if (const auto* d = std::get_if<double>(&it->second)) return *d;
  if (const auto* v32 = std::get_if<int32_t>(&it->second))
    return static_cast<double>(*v32);
  if (const auto* v64 = std::get_if<int64_t>(&it->second))
    return static_cast<double>(*v64);
  return fallback;
}

int SanitizeTargetFps(int fps) {
  if (fps <= 0) return 0;  // 0 = Unlimited
  return std::clamp(fps, 15, 360);
}

struct SharedSurface {
  ComPtr<ID3D11Texture2D> texture;
  ComPtr<ID3D11RenderTargetView> rtv;
  HANDLE shared_handle = nullptr;
  uint32_t width = 0;
  uint32_t height = 0;
};

struct GpuDescriptorHolder {
  ComPtr<ID3D11Texture2D> keep_alive;
  FlutterDesktopGpuSurfaceDescriptor descriptor{};
};

void ReleaseGpuDescriptor(void* release_context) {
  delete static_cast<GpuDescriptorHolder*>(release_context);
}

bool CreateD3D11Device(IDXGIAdapter* preferred_adapter,
                       ComPtr<ID3D11Device>& outDevice,
                       ComPtr<ID3D11DeviceContext>& outContext) {
  UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
  const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1,
                                      D3D_FEATURE_LEVEL_11_0};
  D3D_FEATURE_LEVEL outLevel = D3D_FEATURE_LEVEL_11_0;
  HRESULT hr = E_FAIL;
  if (preferred_adapter) {
    hr = D3D11CreateDevice(preferred_adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                           flags, levels, ARRAYSIZE(levels), D3D11_SDK_VERSION,
                           &outDevice, &outLevel, &outContext);
  }
  if (FAILED(hr) || !outDevice) {
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                           levels, ARRAYSIZE(levels), D3D11_SDK_VERSION,
                           &outDevice, &outLevel, &outContext);
  }
  if (FAILED(hr) || !outDevice) {
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
                           levels, ARRAYSIZE(levels), D3D11_SDK_VERSION,
                           &outDevice, &outLevel, &outContext);
  }
  return SUCCEEDED(hr) && outDevice && outContext;
}

struct ObsConfig {
  bool spoutEnabled = false;
  std::string spoutSenderName = "QiTide LangRig Studio";
  bool cleanWindowOpen = false;
  uint32_t width = 1080;
  uint32_t height = 1080;
  std::string backdrop = "transparent";  // transparent | chromaGreen | chromaBlue | dark | #RRGGBB
  bool alwaysOnTop = false;
  bool clickThrough = false;
  bool followStudioView = true;
  float zoom = 1.02f;
  float panX = 0.0f;
  float panY = 0.0f;
};

struct UiEvent {
  std::string method;
  flutter::EncodableValue payload;
};

// Fair UI-priority mutex with condition_variable wake (zero ::Sleep(1) 15.6ms OS tick stalls
// and zero busy-wait CPU spin!): prevents uncapped RenderLoop from starving UI/HTTP method calls.
class PriorityEngineMutex {
 public:
  void lock() {
    {
      std::lock_guard<std::mutex> lk(wait_mu_);
      ++ui_waiters_;
    }
    mu_.lock();
  }
  void unlock() {
    mu_.unlock();
    bool notify = false;
    {
      std::lock_guard<std::mutex> lk(wait_mu_);
      if (--ui_waiters_ == 0) notify = true;
    }
    if (notify) wait_cv_.notify_all();
  }

  void LockRender(const std::atomic<bool>& shutting_down) {
    {
      std::unique_lock<std::mutex> lk(wait_mu_);
      if (ui_waiters_ > 0 && !shutting_down.load(std::memory_order_acquire)) {
        wait_cv_.wait(lk, [&]() {
          return ui_waiters_ == 0 || shutting_down.load(std::memory_order_acquire);
        });
      }
    }
    mu_.lock();
  }
  void UnlockRender() { mu_.unlock(); }
  void WakeAll() { wait_cv_.notify_all(); }

 private:
  std::mutex mu_;
  std::mutex wait_mu_;
  std::condition_variable wait_cv_;
  int ui_waiters_ = 0;
};

struct RenderLockGuard {
  PriorityEngineMutex& mu;
  RenderLockGuard(PriorityEngineMutex& m, const std::atomic<bool>& shutting_down) : mu(m) {
    mu.LockRender(shutting_down);
  }
  ~RenderLockGuard() { mu.UnlockRender(); }
};

}  // namespace

struct LangRigFlutterBridge::Impl {
  HWND hwnd = nullptr;
  HWND flutter_view_hwnd = nullptr;
  flutter::TextureRegistrar* texture_registrar = nullptr;
  ComPtr<IDXGIAdapter> preferred_adapter;
  std::unique_ptr<flutter::MethodChannel<flutter::EncodableValue>> channel;
  std::unique_ptr<flutter::TextureVariant> texture_variant;
  int64_t texture_id = -1;

  ComPtr<ID3D11Device> d3d_device;
  ComPtr<ID3D11DeviceContext> d3d_context;
  ComPtr<IDXGIAdapter3> cached_adapter3;
  std::string cached_adapter_name;
  mutable json cached_vram_json;

  // Protects all D3D11 immediate-context, LangRigEngine, VTS, Spout2, and config access.
  mutable PriorityEngineMutex engine_mutex;

  // Persistent single DXGI shared surface (constant handle -> zero ANGLE re-import!)
  // paired with a private offscreen backbuffer so Flutter never samples a mid-draw frame.
  std::mutex surface_mutex;
  SharedSurface shared_surface;
  ComPtr<ID3D11Texture2D> stage_back_texture;
  ComPtr<ID3D11RenderTargetView> stage_back_rtv;
  uint32_t target_width = 768;
  uint32_t target_height = 960;

  langrig::LangRigEngine rig;
  qitide::VtsUdpTracker vts;
  langrig::ViewConfig view_cfg;

  // OBS output & Native Direct-Flip Stage Window
  ObsConfig obs_cfg;
  qitide::Spout2Sender spout_sender;
  qitide::ObsOutputWindow obs_window;
  qitide::StageSwapChainWindow native_stage;
  bool stage_dark_theme = false;
  bool stage_force_present = true;

  // Dedicated high-precision render thread
  std::thread render_thread;
  std::atomic<bool> render_running{false};
  std::atomic<bool> shutting_down{false};
  std::atomic<int> target_fps{60};
  std::atomic<float> current_fps{60.0f};
  std::atomic<float> presented_fps{0.0f};
  std::atomic<float> deform_hz{0.0f};
  std::atomic<float> window_skip_pct{0.0f};
  std::atomic<float> gaze_ipc_hz{0.0f};
  std::atomic<float> gaze_glide_hz{0.0f};
  std::atomic<int> gaze_ipc_counter{0};
  int gaze_glide_counter = 0;
  std::atomic<float> avg_render_ms{1.0f};
  std::atomic<float> avg_deform_ms{0.0f};
  std::atomic<float> avg_draw_ms{0.0f};
  std::atomic<float> avg_present_ms{0.0f};
  std::atomic<float> avg_gpu_ms{0.0f};
  std::atomic<float> gpu_util_pct{0.0f};
  std::atomic<bool> render_paused{false};

  // Non-blocking 8-slot D3D11 hardware GPU timestamp query ring (ZERO GPU stall!)
  // + 5-sample sliding median filter to reject single-frame WDDM preemption outliers!
  struct GpuTimerSlot {
    ComPtr<ID3D11Query> disjoint;
    ComPtr<ID3D11Query> start;
    ComPtr<ID3D11Query> end;
    bool in_flight = false;
  };
  static constexpr size_t kGpuTimerSlots = 8;
  std::array<GpuTimerSlot, kGpuTimerSlots> gpu_timers_{};
  size_t gpu_timer_write_idx_ = 0;
  std::array<double, 9> gpu_ms_ring_{};
  size_t gpu_ms_ring_count_ = 0;
  size_t gpu_ms_ring_pos_ = 0;
  bool gpu_ms_initialized_ = false;
  double gpu_busy_window_ms_ = 0.0;
  double smooth_pres_fps_ = 0.0;
  std::atomic<float> stage_render_scale{1.0f};

  // OS-native resource allocation & anti-stutter controls (tuned for 99%-GPU 3D games + OBS streaming!)
  std::string resource_profile = "balanced";  // low | balanced | high | custom
  std::atomic<int> cpu_priority_tier{1};      // 0 = low (BELOW_NORMAL, no EcoQoS), 1 = normal, 2 = high (ABOVE_NORMAL + MMCSS)
  std::atomic<int> gpu_priority_tier{1};      // 0 = low (DXGI 0), 1 = balanced (+1 anti-starve), 2 = high (+3 stream priority)
  std::atomic<int> tracking_opt_tier{1};      // 0 = off (1:1 full), 1 = balanced, 2 = eco
  std::atomic<bool> zero_submit_skip{true};   // Skip D3D11 draw/present on zero-visual-change frames
  int applied_render_cpu_tier_ = -1;
  HANDLE render_mmcss_handle_ = nullptr;

  static void ApplyThreadQoS(HANDLE hThread, int tier, HANDLE* ioMmcssHandle = nullptr) {
    if (!hThread) return;
    const int clamped = std::clamp(tier, 0, 2);

    // Explicitly disable thread-level Win11 EcoQoS (EXECUTION_SPEED throttling causes timer
    // coalescing and 15-32ms micro-stutters when a 3D game is focused in the foreground!).
    struct LocalPowerThrottlingState {
      ULONG Version;
      ULONG ControlMask;
      ULONG StateMask;
    };
    using SetThreadInfoFn = BOOL(WINAPI*)(HANDLE, INT, LPVOID, DWORD);
    static const SetThreadInfoFn pSetThreadInfo = []() -> SetThreadInfoFn {
      HMODULE hK32 = ::GetModuleHandleW(L"kernel32.dll");
      return hK32 ? reinterpret_cast<SetThreadInfoFn>(::GetProcAddress(hK32, "SetThreadInformation"))
                  : nullptr;
    }();
    if (pSetThreadInfo) {
      LocalPowerThrottlingState pts = {};
      pts.Version = 1;
      pts.ControlMask = 1;  // THREAD_POWER_THROTTLING_EXECUTION_SPEED
      pts.StateMask = 0u;   // Never throttle render thread during gaming/streaming
      pSetThreadInfo(hThread, 3 /* ThreadPowerThrottling */, &pts, sizeof(pts));
    }

    // Optional Windows MMCSS ("Games" real-time multimedia class) for High tier so Live2D + OBS
    // stay silky-smooth even when a 3D game + software/NVENC encoding saturate CPU cores!
    if (ioMmcssHandle) {
      using AvSetFn = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
      using AvRevFn = BOOL(WINAPI*)(HANDLE);
      static HMODULE hAvrt = ::LoadLibraryW(L"avrt.dll");
      static const AvSetFn pAvSet = hAvrt
          ? reinterpret_cast<AvSetFn>(::GetProcAddress(hAvrt, "AvSetMmThreadCharacteristicsW"))
          : nullptr;
      static const AvRevFn pAvRev = hAvrt
          ? reinterpret_cast<AvRevFn>(::GetProcAddress(hAvrt, "AvRevertMmThreadCharacteristics"))
          : nullptr;
      if (clamped == 2) {
        if (!*ioMmcssHandle && pAvSet) {
          DWORD taskIdx = 0;
          *ioMmcssHandle = pAvSet(L"Games", &taskIdx);
        }
      } else if (*ioMmcssHandle && pAvRev) {
        pAvRev(*ioMmcssHandle);
        *ioMmcssHandle = nullptr;
      }
    }

    const int winPrio =
        (clamped == 0) ? THREAD_PRIORITY_BELOW_NORMAL
        : (clamped == 2) ? THREAD_PRIORITY_ABOVE_NORMAL
                         : THREAD_PRIORITY_NORMAL;
    ::SetThreadPriority(hThread, winPrio);
  }

  void ApplyGpuPriorityLocked() {
    if (!d3d_device) return;
    const int tier = std::clamp(gpu_priority_tier.load(std::memory_order_relaxed), 0, 2);
    // Avoid negative DXGI priorities (-4 gets completely starved for 50-200ms behind a 99%-GPU 3D game!).
    // Our Live2D render only takes ~0.20ms (~1% GPU at P0), so 0 / +1 / +3 prevents game starvation
    // while costing the game <1% FPS (and Low profile still cuts GPU fillrate 44% via 75% renderScale).
    const INT dxgiPrio = (tier == 0) ? 0 : (tier == 2 ? 3 : 1);
    const UINT maxLatency = 3u;  // Matches triple-buffered FLIP_DISCARD so Present never stalls behind games!
    ComPtr<IDXGIDevice1> dxgiDev1;
    if (SUCCEEDED(d3d_device.As(&dxgiDev1)) && dxgiDev1) {
      dxgiDev1->SetGPUThreadPriority(dxgiPrio);
      dxgiDev1->SetMaximumFrameLatency(maxLatency);
    } else {
      ComPtr<IDXGIDevice> dxgiDev;
      if (SUCCEEDED(d3d_device.As(&dxgiDev)) && dxgiDev) {
        dxgiDev->SetGPUThreadPriority(dxgiPrio);
      }
    }
  }

  // Lightweight process CPU% (2-second rolling window eliminates 15.6ms kernel tick quantization!)
  // & RAM/System Memory metrics
  struct CpuSnap {
    LONGLONG qpc = 0;
    uint64_t proc100ns = 0;
  };
  mutable std::array<CpuSnap, 6> cpu_hist_{};
  mutable size_t cpu_hist_count_ = 0;
  mutable size_t cpu_hist_head_ = 0;
  mutable int logical_cpu_cores_ = 1;
  mutable double last_proc_cpu_pct_ = 0.0;
  mutable double last_proc_cpu_1c_pct_ = 0.0;
  mutable double last_ram_ws_mb_ = 0.0;
  mutable double last_ram_private_mb_ = 0.0;
  mutable double last_sys_ram_used_gb_ = 0.0;
  mutable double last_sys_ram_total_gb_ = 0.0;
  mutable int last_sys_ram_load_pct_ = 0;

  void InitGpuTimersLocked() {
    if (!d3d_device) return;
    D3D11_QUERY_DESC dd = {};
    dd.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
    D3D11_QUERY_DESC td = {};
    td.Query = D3D11_QUERY_TIMESTAMP;
    for (auto& s : gpu_timers_) {
      s.in_flight = false;
      d3d_device->CreateQuery(&dd, &s.disjoint);
      d3d_device->CreateQuery(&td, &s.start);
      d3d_device->CreateQuery(&td, &s.end);
    }
    gpu_timer_write_idx_ = 0;
    gpu_ms_ring_.fill(0.0);
    gpu_ms_ring_count_ = 0;
    gpu_ms_ring_pos_ = 0;
    gpu_ms_initialized_ = false;
    gpu_busy_window_ms_ = 0.0;
  }

  void ReleaseGpuTimersLocked() {
    for (auto& s : gpu_timers_) {
      s.disjoint.Reset();
      s.start.Reset();
      s.end.Reset();
      s.in_flight = false;
    }
  }

  void HarvestGpuTimersLocked() {
    if (!d3d_context) return;
    for (auto& s : gpu_timers_) {
      if (!s.in_flight || !s.disjoint || !s.start || !s.end) continue;
      D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disj = {};
      HRESULT hr = d3d_context->GetData(s.disjoint.Get(), &disj, sizeof(disj), D3D11_ASYNC_GETDATA_DONOTFLUSH);
      if (hr != S_OK) continue;
      uint64_t tStart = 0, tEnd = 0;
      if (d3d_context->GetData(s.start.Get(), &tStart, sizeof(tStart), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
      if (d3d_context->GetData(s.end.Get(), &tEnd, sizeof(tEnd), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
      s.in_flight = false;
      if (!disj.Disjoint && disj.Frequency > 0 && tEnd >= tStart) {
        const double ms = (static_cast<double>(tEnd - tStart) * 1000.0) / static_cast<double>(disj.Frequency);
        if (ms >= 0.0 && ms < 250.0) {
          gpu_ms_ring_[gpu_ms_ring_pos_] = ms;
          gpu_ms_ring_pos_ = (gpu_ms_ring_pos_ + 1) % gpu_ms_ring_.size();
          if (gpu_ms_ring_count_ < gpu_ms_ring_.size()) gpu_ms_ring_count_++;

          // Median-of-9 filter cleanly rejects single-frame WDDM/DWM preemption stalls & P-state jitter
          // while preserving exact sustained GPU execution cost!
          std::array<double, 9> sorted = gpu_ms_ring_;
          std::sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(gpu_ms_ring_count_));
          const double medMs = sorted[gpu_ms_ring_count_ / 2];

          gpu_busy_window_ms_ += medMs;
          if (!gpu_ms_initialized_) {
            avg_gpu_ms.store(static_cast<float>(medMs), std::memory_order_relaxed);
            gpu_ms_initialized_ = true;
          } else {
            const float prev = avg_gpu_ms.load(std::memory_order_relaxed);
            avg_gpu_ms.store(prev * 0.85f + static_cast<float>(medMs) * 0.15f, std::memory_order_relaxed);
          }
        }
      }
    }
  }

  void SampleProcessCpuAndMemoryLocked() const {
    static const double kQpcToSec = []() {
      LARGE_INTEGER f = {};
      ::QueryPerformanceFrequency(&f);
      return 1.0 / static_cast<double>(f.QuadPart > 0 ? f.QuadPart : 1);
    }();
    static const int kLogicalCores = []() {
      SYSTEM_INFO si = {};
      ::GetSystemInfo(&si);
      return std::max(1, static_cast<int>(si.dwNumberOfProcessors));
    }();
    logical_cpu_cores_ = kLogicalCores;

    FILETIME ftCreate = {}, ftExit = {}, ftKernel = {}, ftUser = {};
    LARGE_INTEGER nowQpc = {};
    ::QueryPerformanceCounter(&nowQpc);
    if (::GetProcessTimes(::GetCurrentProcess(), &ftCreate, &ftExit, &ftKernel, &ftUser)) {
      const uint64_t k100 = (static_cast<uint64_t>(ftKernel.dwHighDateTime) << 32) | ftKernel.dwLowDateTime;
      const uint64_t u100 = (static_cast<uint64_t>(ftUser.dwHighDateTime) << 32) | ftUser.dwLowDateTime;
      const uint64_t total100 = k100 + u100;
      if (cpu_hist_count_ == 0) {
        cpu_hist_[0] = {nowQpc.QuadPart, total100};
        cpu_hist_count_ = 1;
        cpu_hist_head_ = 1;
      } else {
        const size_t newestIdx = (cpu_hist_head_ + cpu_hist_.size() - 1) % cpu_hist_.size();
        const double sinceNewest = (nowQpc.QuadPart - cpu_hist_[newestIdx].qpc) * kQpcToSec;
        if (sinceNewest >= 0.45) {
          cpu_hist_[cpu_hist_head_] = {nowQpc.QuadPart, total100};
          cpu_hist_head_ = (cpu_hist_head_ + 1) % cpu_hist_.size();
          if (cpu_hist_count_ < cpu_hist_.size()) cpu_hist_count_++;
        }
        // Compute CPU% across the oldest snapshot in the ~2.0s rolling window to completely eliminate
        // 15.625ms Windows kernel timer tick quantization (no 0.00% <-> 2.04% jumps!)
        const size_t oldestIdx = (cpu_hist_count_ < cpu_hist_.size()) ? 0 : cpu_hist_head_;
        const double wallSec = (nowQpc.QuadPart - cpu_hist_[oldestIdx].qpc) * kQpcToSec;
        if (wallSec >= 0.40 && total100 >= cpu_hist_[oldestIdx].proc100ns) {
          const double procSec = static_cast<double>(total100 - cpu_hist_[oldestIdx].proc100ns) * 1e-7;
          last_proc_cpu_1c_pct_ = std::clamp((procSec / wallSec) * 100.0, 0.0, 100.0 * kLogicalCores);
          last_proc_cpu_pct_ = std::clamp(last_proc_cpu_1c_pct_ / static_cast<double>(kLogicalCores), 0.0, 100.0);
        }
      }
    }

    PROCESS_MEMORY_COUNTERS_EX pmc = {};
    pmc.cb = sizeof(pmc);
    if (::K32GetProcessMemoryInfo(::GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
      last_ram_ws_mb_ = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
      last_ram_private_mb_ = static_cast<double>(pmc.PrivateUsage) / (1024.0 * 1024.0);
    }

    MEMORYSTATUSEX msx = {};
    msx.dwLength = sizeof(msx);
    if (::GlobalMemoryStatusEx(&msx)) {
      const double gb = 1024.0 * 1024.0 * 1024.0;
      last_sys_ram_total_gb_ = static_cast<double>(msx.ullTotalPhys) / gb;
      last_sys_ram_used_gb_ = static_cast<double>(msx.ullTotalPhys - msx.ullAvailPhys) / gb;
      last_sys_ram_load_pct_ = static_cast<int>(msx.dwMemoryLoad);
    }
  }

  // Dedicated zero-contention queue for high-frequency parameter / mouse-gaze updates
  // so 30Hz gaze or HTTP param patches never block on D3D11 rendering or stall RenderLoop!
  std::mutex pending_params_mutex;
  bool pending_params_dirty = false;
  bool pending_params_reset = false;
  std::unordered_map<std::string, float> pending_params_map;
  bool pending_gaze_dirty = false;
  float pending_gaze_ax = 0.0f;
  float pending_gaze_ay = 0.0f;
  float pending_gaze_ex = 0.0f;
  float pending_gaze_ey = 0.0f;

  // Smooth C++ exponential gaze glide: paces 30Hz mouse IPC smoothly at adaptive 35-60 Hz
  // (never over-deforming at 120-180 Hz!) and snaps cleanly when settled for Zero-Submit Skip!
  bool gaze_glide_active = false;
  float gaze_glide_accum_dt = 0.0f;
  float gaze_target_ax = 0.0f;
  float gaze_target_ay = 0.0f;
  float gaze_target_ex = 0.0f;
  float gaze_target_ey = 0.0f;
  float gaze_cur_ax = 0.0f;
  float gaze_cur_ay = 0.0f;
  float gaze_cur_ex = 0.0f;
  float gaze_cur_ey = 0.0f;

  void DrainPendingParamsLocked(float dt = 0.0f) {
    bool has_map = false;
    bool do_reset = false;
    std::unordered_map<std::string, float> patch;
    bool has_gaze = false;
    float gax = 0.0f, gay = 0.0f, gex = 0.0f, gey = 0.0f;
    {
      std::lock_guard<std::mutex> lk(pending_params_mutex);
      if (pending_params_dirty) {
        has_map = true;
        do_reset = pending_params_reset;
        patch.swap(pending_params_map);
        pending_params_dirty = false;
        pending_params_reset = false;
      }
      if (pending_gaze_dirty) {
        has_gaze = true;
        gax = pending_gaze_ax;
        gay = pending_gaze_ay;
        gex = pending_gaze_ex;
        gey = pending_gaze_ey;
        pending_gaze_dirty = false;
      }
    }
    if (has_map) {
      if (do_reset ||
          patch.count("ParamAngleX") || patch.count("ParamAngleY") ||
          patch.count("ParamEyeBallX") || patch.count("ParamEyeBallY")) {
        gaze_glide_active = false;
        gaze_glide_accum_dt = 0.0f;
      }
      rig.SetParametersPatch(patch, do_reset);
    }
    if (has_gaze) {
      if (!gaze_glide_active) {
        gaze_cur_ax = rig.GetUiParameter(langrig::ParamId::ParamAngleX);
        gaze_cur_ay = rig.GetUiParameter(langrig::ParamId::ParamAngleY);
        gaze_cur_ex = rig.GetUiParameter(langrig::ParamId::ParamEyeBallX);
        gaze_cur_ey = rig.GetUiParameter(langrig::ParamId::ParamEyeBallY);
        gaze_glide_accum_dt = 0.03f;  // Immediate first step on new cursor move!
      }
      gaze_target_ax = gax;
      gaze_target_ay = gay;
      gaze_target_ex = gex;
      gaze_target_ey = gey;
      gaze_glide_active = true;
    }
    if (gaze_glide_active) {
      if (dt <= 0.0f) {
        gaze_cur_ax = gaze_target_ax;
        gaze_cur_ay = gaze_target_ay;
        gaze_cur_ex = gaze_target_ex;
        gaze_cur_ey = gaze_target_ey;
        gaze_glide_active = false;
        gaze_glide_accum_dt = 0.0f;
      } else {
        gaze_glide_accum_dt += dt;
        const int trackTier = tracking_opt_tier.load(std::memory_order_relaxed);
        const float distDeg =
            std::fabs(gaze_target_ax - gaze_cur_ax) + std::fabs(gaze_target_ay - gaze_cur_ay);
        const float stepInterval =
            (trackTier == 0) ? 0.0f  // Full-rate every frame (zero skipping)
            : (trackTier == 2) ? ((distDeg > 2.8f) ? 0.025f : 0.042f)   // 24-40 Hz eco
                               : ((distDeg > 2.2f) ? 0.0155f : 0.028f); // 35-60 Hz balanced
        if (trackTier > 0 && gaze_glide_accum_dt < stepInterval) {
          return;
        }
        const float stepDt = std::min(0.05f, gaze_glide_accum_dt);
        gaze_glide_accum_dt = 0.0f;
        gaze_glide_counter++;
        const float alpha = 1.0f - std::exp(-stepDt / 0.042f);
        gaze_cur_ax += (gaze_target_ax - gaze_cur_ax) * alpha;
        gaze_cur_ay += (gaze_target_ay - gaze_cur_ay) * alpha;
        gaze_cur_ex += (gaze_target_ex - gaze_cur_ex) * alpha;
        gaze_cur_ey += (gaze_target_ey - gaze_cur_ey) * alpha;
        if (std::fabs(gaze_target_ax - gaze_cur_ax) < 0.04f &&
            std::fabs(gaze_target_ay - gaze_cur_ay) < 0.04f &&
            std::fabs(gaze_target_ex - gaze_cur_ex) < 0.003f &&
            std::fabs(gaze_target_ey - gaze_cur_ey) < 0.003f) {
          gaze_cur_ax = gaze_target_ax;
          gaze_cur_ay = gaze_target_ay;
          gaze_cur_ex = gaze_target_ex;
          gaze_cur_ey = gaze_target_ey;
          gaze_glide_active = false;
        }
      }
      rig.SetParameterById(langrig::ParamId::ParamAngleX, gaze_cur_ax);
      rig.SetParameterById(langrig::ParamId::ParamAngleY, gaze_cur_ay);
      rig.SetParameterById(langrig::ParamId::ParamEyeBallX, gaze_cur_ex);
      rig.SetParameterById(langrig::ParamId::ParamEyeBallY, gaze_cur_ey);
    }
  }

  // Render-thread -> UI-thread MethodChannel event queue
  std::mutex ui_events_mutex;
  std::deque<UiEvent> ui_events;

  void PostUiEvent(std::string method, flutter::EncodableValue payload) {
    if (shutting_down.load(std::memory_order_acquire)) return;
    bool need_post = false;
    {
      std::lock_guard<std::mutex> lock(ui_events_mutex);
      // Coalesce repeated onStatus events so the queue never grows unbounded.
      if (method == "onStatus") {
        bool replaced = false;
        for (auto& ev : ui_events) {
          if (ev.method == "onStatus") {
            ev.payload = std::move(payload);
            replaced = true;
            break;
          }
        }
        if (!replaced) {
          need_post = ui_events.empty();
          ui_events.push_back(UiEvent{std::move(method), std::move(payload)});
        }
      } else {
        need_post = ui_events.empty();
        ui_events.push_back(UiEvent{std::move(method), std::move(payload)});
      }
    }
    if (need_post && hwnd && ::IsWindow(hwnd)) {
      ::PostMessageW(hwnd, kWmAppLangRigEvents, 0, 0);
    }
  }

  void FlushUiEvents() {
    if (shutting_down.load(std::memory_order_acquire) || !channel) return;
    std::deque<UiEvent> batch;
    {
      std::lock_guard<std::mutex> lock(ui_events_mutex);
      batch.swap(ui_events);
    }
    for (auto& ev : batch) {
      if (shutting_down.load(std::memory_order_acquire)) break;
      channel->InvokeMethod(
          ev.method,
          std::make_unique<flutter::EncodableValue>(std::move(ev.payload)));
    }
  }

  bool CreateSharedSurfacesLocked(uint32_t w, uint32_t h) {
    if (!d3d_device) return false;
    w = std::clamp(w, 64u, 4096u);
    h = std::clamp(h, 64u, 4096u);

    // 1. Private non-shared render target where LangRig draws the frame cleanly
    D3D11_TEXTURE2D_DESC back_desc = {};
    back_desc.Width = w;
    back_desc.Height = h;
    back_desc.MipLevels = 1;
    back_desc.ArraySize = 1;
    back_desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    back_desc.SampleDesc.Count = 1;
    back_desc.Usage = D3D11_USAGE_DEFAULT;
    back_desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

    ComPtr<ID3D11Texture2D> next_back_tex;
    ComPtr<ID3D11RenderTargetView> next_back_rtv;
    HRESULT hr = d3d_device->CreateTexture2D(&back_desc, nullptr, &next_back_tex);
    if (FAILED(hr) || !next_back_tex) return false;
    hr = d3d_device->CreateRenderTargetView(next_back_tex.Get(), nullptr, &next_back_rtv);
    if (FAILED(hr) || !next_back_rtv) return false;

    // 2. Single persistent DXGI shared surface presented to Flutter (stable HANDLE across frames!)
    D3D11_TEXTURE2D_DESC shared_desc = back_desc;
    shared_desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED;

    SharedSurface next_shared;
    hr = d3d_device->CreateTexture2D(&shared_desc, nullptr, &next_shared.texture);
    if (FAILED(hr) || !next_shared.texture) return false;

    hr = d3d_device->CreateRenderTargetView(next_shared.texture.Get(), nullptr, &next_shared.rtv);
    if (FAILED(hr) || !next_shared.rtv) return false;

    ComPtr<IDXGIResource> dxgi_res;
    hr = next_shared.texture.As(&dxgi_res);
    if (FAILED(hr) || !dxgi_res) return false;
    HANDLE hShared = nullptr;
    hr = dxgi_res->GetSharedHandle(&hShared);
    if (FAILED(hr) || !hShared) return false;

    next_shared.shared_handle = hShared;
    next_shared.width = w;
    next_shared.height = h;

    stage_back_texture = std::move(next_back_tex);
    stage_back_rtv = std::move(next_back_rtv);
    shared_surface = std::move(next_shared);
    target_width = w;
    target_height = h;
    return true;
  }

  void ReleaseFlutterSharedSurfacesLocked() {
    std::lock_guard<std::mutex> slock(surface_mutex);
    shared_surface = SharedSurface{};
    stage_back_rtv.Reset();
    stage_back_texture.Reset();
  }

  langrig::ViewConfig BuildObsViewConfigLocked() const {
    langrig::ViewConfig cfg = view_cfg;
    cfg.showMeshWireframe = false;
    cfg.showSkeletonOverlay = false;
    cfg.renderPaused = false;
    if (!obs_cfg.followStudioView) {
      cfg.zoom = obs_cfg.zoom;
      cfg.panX = obs_cfg.panX;
      cfg.panY = obs_cfg.panY;
    } else {
      cfg = rig.ApplySmoothedCamera(cfg);
    }
    ApplyBackdropToView(obs_cfg.backdrop, cfg);
    return cfg;
  }

  json BuildObsStatusJsonLocked() const {
    return json{
        {"spoutEnabled", obs_cfg.spoutEnabled},
        {"spoutActive", spout_sender.IsActive()},
        {"spoutSenderName",
         spout_sender.IsActive() ? spout_sender.SenderName()
                                 : obs_cfg.spoutSenderName},
        {"cleanWindowOpen", obs_window.IsOpen()},
        {"width", obs_cfg.width},
        {"height", obs_cfg.height},
        {"backdrop", obs_cfg.backdrop},
        {"alwaysOnTop", obs_cfg.alwaysOnTop},
        {"clickThrough", obs_cfg.clickThrough},
        {"followStudioView", obs_cfg.followStudioView},
        {"zoom", obs_cfg.zoom},
        {"panX", obs_cfg.panX},
        {"panY", obs_cfg.panY},
    };
  }

  void CacheAdapterInfoLocked() {
    cached_adapter3.Reset();
    cached_adapter_name.clear();
    if (!d3d_device) return;
    ComPtr<IDXGIDevice> dxgiDev;
    if (SUCCEEDED(d3d_device.As(&dxgiDev)) && dxgiDev) {
      ComPtr<IDXGIAdapter> adapter;
      if (SUCCEEDED(dxgiDev->GetAdapter(&adapter)) && adapter) {
        DXGI_ADAPTER_DESC adesc = {};
        if (SUCCEEDED(adapter->GetDesc(&adesc))) {
          char utf8[256] = {};
          ::WideCharToMultiByte(CP_UTF8, 0, adesc.Description, -1, utf8, sizeof(utf8) - 1, nullptr, nullptr);
          cached_adapter_name = utf8;
        }
        adapter.As(&cached_adapter3);
      }
    }
  }

  json BuildVramBreakdownJsonLocked() const {
    auto toMB = [](uint64_t b) {
      return std::round((static_cast<double>(b) / (1024.0 * 1024.0)) * 100.0) / 100.0;
    };
    json j = rig.GetVramBreakdownJson();

    const uint64_t flutterStageBytes =
        shared_surface.texture
            ? (static_cast<uint64_t>(kStageSurfaceCount) * shared_surface.width * shared_surface.height * 4ull)
            : 0ull;
    const uint64_t nativeStageBytes = native_stage.GetAllocatedVramBytes();
    const uint64_t stageBytes = flutterStageBytes + nativeStageBytes;
    const uint64_t spoutBytes =
        spout_sender.IsActive()
            ? (3ull * static_cast<uint64_t>(spout_sender.Width()) * spout_sender.Height() * 4ull)
            : 0ull;
    const uint64_t obsWinBytes =
        obs_window.IsOpen()
            ? (2ull * obs_cfg.width * obs_cfg.height * 4ull)
            : 0ull;
    const double engineOwnedMB = j.value("engineOwnedTotalMB", 0.0);
    const double bridgeOwnedMB = toMB(stageBytes + spoutBytes + obsWinBytes);
    const double trackedTotalMB = std::round((engineOwnedMB + bridgeOwnedMB) * 100.0) / 100.0;

    j["stageSurfacesMB"] = toMB(stageBytes);
    j["stageSurfaceCount"] = (nativeStageBytes > 0 ? 3 : 0) + (flutterStageBytes > 0 ? kStageSurfaceCount : 0);
    j["nativeStageActive"] = native_stage.IsActive();
    j["deformMs"] = std::round(avg_deform_ms.load(std::memory_order_relaxed) * 100.0) / 100.0;
    j["drawMs"] = std::round(avg_draw_ms.load(std::memory_order_relaxed) * 100.0) / 100.0;
    j["presentMs"] = std::round(avg_present_ms.load(std::memory_order_relaxed) * 100.0) / 100.0;
    j["stageWidth"] = target_width;
    j["stageHeight"] = target_height;
    j["spoutTextureMB"] = toMB(spoutBytes);
    j["obsWindowSwapChainMB"] = toMB(obsWinBytes);
    j["trackedAppTotalMB"] = trackedTotalMB;

    double dxgiLocalMB = 0.0;
    double dxgiBudgetMB = 0.0;
    double dxgiSharedMB = 0.0;
    if (cached_adapter3) {
      DXGI_QUERY_VIDEO_MEMORY_INFO localInfo = {};
      if (SUCCEEDED(cached_adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &localInfo))) {
        dxgiLocalMB = toMB(localInfo.CurrentUsage);
        dxgiBudgetMB = toMB(localInfo.Budget);
      }
      DXGI_QUERY_VIDEO_MEMORY_INFO nonLocalInfo = {};
      if (SUCCEEDED(cached_adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &nonLocalInfo))) {
        dxgiSharedMB = toMB(nonLocalInfo.CurrentUsage);
      }
    }
    const double overheadMB =
        std::round(std::max(0.0, dxgiLocalMB - trackedTotalMB) * 100.0) / 100.0;
    j["adapterName"] = cached_adapter_name;
    j["dxgiLocalUsageMB"] = dxgiLocalMB;
    j["dxgiLocalBudgetMB"] = dxgiBudgetMB;
    j["dxgiSharedUsageMB"] = dxgiSharedMB;
    j["flutterAndDriverOverheadMB"] = overheadMB;
    cached_vram_json = j;
    return j;
  }

  json BuildFullStatusJsonLocked(bool refresh_vram = true) const {
    SampleProcessCpuAndMemoryLocked();
    const float fps = current_fps.load(std::memory_order_relaxed);
    const float pres_fps = presented_fps.load(std::memory_order_relaxed);
    const float def_hz = deform_hz.load(std::memory_order_relaxed);
    const float skip_pct = window_skip_pct.load(std::memory_order_relaxed);
    const float render_ms = avg_render_ms.load(std::memory_order_relaxed);
    const float gpu_ms = avg_gpu_ms.load(std::memory_order_relaxed);
    const float gpu_pct = gpu_util_pct.load(std::memory_order_relaxed);
    const double rounded_ms = std::round(static_cast<double>(render_ms) * 100.0) / 100.0;
    auto r1 = [](double v) { return std::round(v * 10.0) / 10.0; };
    auto r2 = [](double v) { return std::round(v * 100.0) / 100.0; };

    json vram_json;
    if (refresh_vram || cached_vram_json.is_null()) {
      vram_json = BuildVramBreakdownJsonLocked();
    } else {
      vram_json = cached_vram_json;
      vram_json["deformMs"] = r2(avg_deform_ms.load(std::memory_order_relaxed));
      vram_json["drawMs"] = r2(avg_draw_ms.load(std::memory_order_relaxed));
      vram_json["presentMs"] = r2(avg_present_ms.load(std::memory_order_relaxed));
      rig.PatchLivePerfIntoJson(vram_json);
    }

    const int pTier = std::clamp(view_cfg.partialDeformTier, 0, 2);
    const int ambHz = (pTier == 0) ? 0 : (pTier == 2 ? 21 : 30);
    const int fastHz = (pTier == 0) ? 0 : (pTier == 2 ? 45 : 60);
    const json vts_json = vts.GetStatusJson();
    const json perf_json = {
        {"fps", r1(fps)},
        {"presentedFps", r1(pres_fps)},
        {"targetFps", target_fps.load(std::memory_order_relaxed)},
        {"renderMs", rounded_ms},
        {"deformMs", r2(avg_deform_ms.load(std::memory_order_relaxed))},
        {"drawMs", r2(avg_draw_ms.load(std::memory_order_relaxed))},
        {"presentMs", r2(avg_present_ms.load(std::memory_order_relaxed))},
        {"gpuFrameMs", r2(gpu_ms)},
        {"gpuUtilPct", r1(gpu_pct)},
        {"gpuName", cached_adapter_name},
        {"cpuPct", r2(last_proc_cpu_pct_)},
        {"cpuOneCorePct", r1(last_proc_cpu_1c_pct_)},
        {"cpuCores", logical_cpu_cores_},
        {"ramWorkingSetMB", r1(last_ram_ws_mb_)},
        {"ramPrivateMB", r1(last_ram_private_mb_)},
        {"sysRamUsedGB", r2(last_sys_ram_used_gb_)},
        {"sysRamTotalGB", r2(last_sys_ram_total_gb_)},
        {"sysRamLoadPct", last_sys_ram_load_pct_},
        {"vramLocalMB", vram_json.value("dxgiLocalUsageMB", 0.0)},
        {"vramBudgetMB", vram_json.value("dxgiLocalBudgetMB", 0.0)},
        {"vramSharedMB", vram_json.value("dxgiSharedUsageMB", 0.0)},
        {"skipPct", r1(skip_pct)},
        {"deformHz", r1(def_hz)},
        {"vtsRawPps", vts_json.value("pps", 0)},
        {"vtsParsedPps", vts_json.value("parsedPps", 0)},
        {"vtsFilterHz", vts_json.value("filterHz", 0)},
        {"gazeIpcHz", r1(gaze_ipc_hz.load(std::memory_order_relaxed))},
        {"gazeGlideHz", r1(gaze_glide_hz.load(std::memory_order_relaxed))},
        {"ambientHz", ambHz},
        {"fastPhysicsHz", fastHz},
        {"deformedParts", vram_json.value("lastDeformedParts", 0)},
        {"deformedVerts", vram_json.value("lastDeformedVerts", 0)},
        {"totalVertices", vram_json.value("totalVertices", 0)},
        {"resourceProfile", resource_profile},
        {"cpuPriority", cpu_priority_tier.load(std::memory_order_relaxed)},
        {"gpuPriority", gpu_priority_tier.load(std::memory_order_relaxed)},
        {"deformThreads", view_cfg.deformThreads},
        {"trackingOptTier", tracking_opt_tier.load(std::memory_order_relaxed)},
        {"partialDeformTier", pTier},
        {"zeroSubmitSkip", zero_submit_skip.load(std::memory_order_relaxed)},
        {"staticCacheTier", view_cfg.staticCacheTier},
        {"renderScale", r2(stage_render_scale.load(std::memory_order_relaxed))},
        {"gpuIdleClockLikely", (gpu_ms >= 1.2f && pres_fps <= 75.0f)},
    };
    return json{
        {"engine", rig.GetStatusJson(fps)},
        {"vts", vts_json},
        {"textureId", texture_id},
        {"surfaceWidth", target_width},
        {"surfaceHeight", target_height},
        {"targetFps", target_fps.load(std::memory_order_relaxed)},
        {"renderMs", rounded_ms},
        {"obs", BuildObsStatusJsonLocked()},
        {"postFx", rig.GetPostFxStatusJson()},
        {"skeleton", rig.GetSkeletonStatusJson()},
        {"motion", rig.GetMotionStatusJson()},
        {"vram", vram_json},
        {"perf", perf_json},
    };
  }

  bool RenderOutputsLocked(float dt,
                           bool render_stage = true,
                           bool force_stage_present = false,
                           bool allow_native_stage = true,
                           bool allow_hidden_native = false) {
    if (shutting_down.load(std::memory_order_acquire) || !d3d_device ||
        !d3d_context || texture_id < 0) {
      return false;
    }

    const bool need_spout = obs_cfg.spoutEnabled && spout_sender.IsActive();
    const bool need_obs_win = obs_window.IsOpen();

    // When main window is minimized and no OBS output is active, do zero GPU/Flutter work!
    if (!render_stage && !need_spout && !need_obs_win) {
      return false;
    }

    bool use_native_stage = render_stage && allow_native_stage &&
                            (allow_hidden_native ? native_stage.IsCreated() : native_stage.IsActive());
    ID3D11RenderTargetView* native_rtv = nullptr;
    ComPtr<ID3D11Texture2D> back_tex;
    ComPtr<ID3D11RenderTargetView> flutter_stage_rtv;
    ComPtr<ID3D11Texture2D> present_shared_tex;
    ID3D11RenderTargetView* stage_rtv = nullptr;
    uint32_t stage_w = 0;
    uint32_t stage_h = 0;

    if (use_native_stage) {
      if (native_stage.PrepareTarget(d3d_device.Get(), d3d_context.Get(), native_rtv, stage_w, stage_h,
                                     allow_hidden_native)) {
        stage_rtv = native_rtv;
        if (stage_w != target_width || stage_h != target_height) {
          target_width = stage_w;
          target_height = stage_h;
          rig.OnResize(stage_w, stage_h);
          const uint32_t obsW = (spout_sender.IsActive() || obs_window.IsOpen()) ? obs_cfg.width : 0u;
          const uint32_t obsH = (spout_sender.IsActive() || obs_window.IsOpen()) ? obs_cfg.height : 0u;
          rig.ReleaseUnusedAuxTargets(target_width, target_height, obsW, obsH);
          force_stage_present = true;
        }
      } else {
        use_native_stage = false;
      }
    }

    if (render_stage && !use_native_stage) {
      std::lock_guard<std::mutex> slock(surface_mutex);
      if (!stage_back_rtv || !shared_surface.texture) {
        CreateSharedSurfacesLocked(target_width, target_height);
        force_stage_present = true;
      }
      back_tex = stage_back_texture;
      flutter_stage_rtv = stage_back_rtv;
      present_shared_tex = shared_surface.texture;
      stage_rtv = flutter_stage_rtv.Get();
      stage_w = shared_surface.width;
      stage_h = shared_surface.height;
      if (!stage_rtv || !back_tex || !present_shared_tex || stage_w == 0 || stage_h == 0) {
        render_stage = false;
      }
    }
    if (!render_stage && !need_spout && !need_obs_win) return false;

    static const double kQpcToMs = []() {
      LARGE_INTEGER f = {};
      ::QueryPerformanceFrequency(&f);
      return 1000.0 / static_cast<double>(f.QuadPart > 0 ? f.QuadPart : 1);
    }();
    LARGE_INTEGER t0 = {}, t1 = {}, t2 = {}, t3 = {};
    ::QueryPerformanceCounter(&t0);

    // Step physics + vertex deformation ONCE upfront!
    if (!rig.StepAndDeform(dt)) return false;
    ::QueryPerformanceCounter(&t1);
    const float deform_ms = static_cast<float>((t1.QuadPart - t0.QuadPart) * kQpcToMs);

    // Harvest any previously completed async GPU timestamp queries!
    HarvestGpuTimersLocked();

    // Dirty-Frame Zero-Submit Skip (user-toggleable!):
    // Also works seamlessly with Spout2! Once the latest rendered Spout2 slot finishes publishing into
    // OBS's persistent shared GPU texture (HasUnpublishedSlot() == false), identical frames skip all
    // D3D11 draw calls, copies, and Flushes while OBS continues sampling the crisp final frame at 60 FPS!
    if (zero_submit_skip.load(std::memory_order_relaxed) &&
        !force_stage_present && !stage_force_present && !rig.LastFrameVisualChanged() &&
        !need_obs_win) {
      if (need_spout && spout_sender.HasUnpublishedSlot()) {
        spout_sender.TryPublishReadySlot(d3d_context.Get(), 2);
      }
      if (!need_spout || !spout_sender.HasUnpublishedSlot()) {
        return false;
      }
    }
    avg_deform_ms.store(avg_deform_ms.load(std::memory_order_relaxed) * 0.85f + deform_ms * 0.15f,
                        std::memory_order_relaxed);

    int active_gpu_slot = -1;
    {
      const size_t idx = gpu_timer_write_idx_ % kGpuTimerSlots;
      auto& s = gpu_timers_[idx];
      if (!s.in_flight && s.disjoint && s.start && s.end) {
        d3d_context->Begin(s.disjoint.Get());
        d3d_context->End(s.start.Get());
        active_gpu_slot = static_cast<int>(idx);
      }
    }

    langrig::ViewConfig stage_view = rig.ApplySmoothedCamera(view_cfg);
    if (use_native_stage && stage_view.transparentBg) {
      stage_view.checkerboardBg = true;
      stage_view.checkerboardDark = stage_dark_theme;
    }

    bool stage_rendered = false;
    bool spout_rendered = false;
    langrig::ViewConfig obs_view;

    if (need_spout || need_obs_win) {
      obs_view = BuildObsViewConfigLocked();
    }

    // Tier 3 Single-Render Dual-Output + Non-Blocking Ping-Pong Double-Buffered Spout2:
    // Render into a free private backbuffer (zero mutex hold, zero blocking GPU fence waits!),
    // blit into Stage & OBS Window, then EndFrame() records GPU fence & publishes atomically!
    bool spout_slot_open = false;
    if (need_spout) {
      spout_sender.EnsureSize(d3d_device.Get(), obs_cfg.width, obs_cfg.height);
      const bool can_share_stage =
          !render_stage ||
          rig.CanBlitObsToStage(obs_view, spout_sender.Width(), spout_sender.Height(),
                                stage_view, stage_w, stage_h);
      if (can_share_stage && spout_sender.BeginFrame(d3d_context.Get())) {
        spout_slot_open = true;
        if (auto* sp_rtv = spout_sender.ActiveBackRtv()) {
          rig.RenderCleanFeed(obs_view, sp_rtv, spout_sender.Width(),
                              spout_sender.Height());
          spout_rendered = true;
        }
        ID3D11RenderTargetView* null_rtv = nullptr;
        d3d_context->OMSetRenderTargets(1, &null_rtv, nullptr);
        if (render_stage && spout_rendered && spout_sender.ActiveBackSrv()) {
          rig.BlitResampledView(spout_sender.ActiveBackSrv(), spout_sender.Width(),
                                spout_sender.Height(), stage_rtv,
                                stage_w, stage_h, obs_view, stage_view);
          stage_rendered = true;
        }
      }
    }

    if (render_stage && !stage_rendered) {
      rig.RenderStage(stage_view, stage_rtv, stage_w, stage_h);
      stage_rendered = true;

      if (need_spout && !spout_rendered && spout_sender.BeginFrame(d3d_context.Get())) {
        spout_slot_open = true;
        if (auto* sp_rtv = spout_sender.ActiveBackRtv()) {
          rig.RenderCleanFeed(obs_view, sp_rtv, spout_sender.Width(),
                              spout_sender.Height());
          spout_rendered = true;
        }
        ID3D11RenderTargetView* null_rtv = nullptr;
        d3d_context->OMSetRenderTargets(1, &null_rtv, nullptr);
      }
    }

    if (need_obs_win) {
      obs_window.RenderAndPresent(
          [&](ID3D11RenderTargetView* win_rtv,
              ID3D11Texture2D* win_backbuf,
              uint32_t win_w,
              uint32_t win_h) {
            if (spout_rendered && spout_sender.ActiveBackTexture() &&
                spout_sender.Width() == win_w &&
                spout_sender.Height() == win_h) {
              d3d_context->CopyResource(win_backbuf, spout_sender.ActiveBackTexture());
            } else if (spout_rendered && spout_sender.ActiveBackSrv() &&
                       rig.CanBlitObsToStage(obs_view, spout_sender.Width(), spout_sender.Height(),
                                             obs_view, win_w, win_h)) {
              rig.BlitResampledView(spout_sender.ActiveBackSrv(), spout_sender.Width(), spout_sender.Height(),
                                    win_rtv, win_w, win_h, obs_view, obs_view);
            } else {
              rig.RenderCleanFeed(obs_view, win_rtv, win_w, win_h);
            }
            ID3D11RenderTargetView* null_rtv = nullptr;
            d3d_context->OMSetRenderTargets(1, &null_rtv, nullptr);
          });
    }

    if (active_gpu_slot >= 0) {
      auto& s = gpu_timers_[static_cast<size_t>(active_gpu_slot)];
      d3d_context->End(s.end.Get());
      d3d_context->End(s.disjoint.Get());
      s.in_flight = true;
      gpu_timer_write_idx_++;
    }
    ::QueryPerformanceCounter(&t2);
    const bool stage_will_submit =
        stage_rendered && (use_native_stage || (present_shared_tex && back_tex));
    if (spout_slot_open) {
      spout_sender.EndFrame(d3d_context.Get(), stage_will_submit);
    }
    if (stage_rendered && use_native_stage) {
      // DirectComposition triple-buffered FLIP_DISCARD Present (~0.03ms CPU) — NEVER wakes Flutter Raster!
      ID3D11RenderTargetView* null_rtv = nullptr;
      d3d_context->OMSetRenderTargets(1, &null_rtv, nullptr);
      native_stage.Present();
      stage_force_present = false;
    } else if (stage_rendered && present_shared_tex && back_tex) {
      // Flutter Texture fallback path (used only while modals/toasts/screenshots overlay the stage)
      ID3D11RenderTargetView* null_rtv = nullptr;
      d3d_context->OMSetRenderTargets(1, &null_rtv, nullptr);
      d3d_context->CopyResource(present_shared_tex.Get(), back_tex.Get());
      d3d_context->Flush();
      texture_registrar->MarkTextureFrameAvailable(texture_id);
      stage_force_present = false;
    } else if (spout_rendered) {
      stage_force_present = false;
    } else if (need_obs_win && !spout_rendered) {
      d3d_context->Flush();
    }
    ::QueryPerformanceCounter(&t3);
    const float draw_ms = static_cast<float>((t2.QuadPart - t1.QuadPart) * kQpcToMs);
    const float pres_ms = static_cast<float>((t3.QuadPart - t2.QuadPart) * kQpcToMs);
    avg_draw_ms.store(avg_draw_ms.load(std::memory_order_relaxed) * 0.85f + draw_ms * 0.15f,
                      std::memory_order_relaxed);
    avg_present_ms.store(avg_present_ms.load(std::memory_order_relaxed) * 0.85f + pres_ms * 0.15f,
                         std::memory_order_relaxed);
    return stage_rendered || spout_rendered || need_obs_win;
  }

  void RenderLoop() {
    ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    // High-resolution Windows waitable timer (sub-millisecond wake accuracy on Win10 1803+ / Win11)
    // without needing system-wide 1kHz timeBeginPeriod(1) interrupts or CPU spin-waits!
    bool high_res_timer = false;
    HANDLE wait_timer = ::CreateWaitableTimerExW(
        nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
        TIMER_ALL_ACCESS);
    if (wait_timer) {
      high_res_timer = true;
    } else {
      ::timeBeginPeriod(1);
      wait_timer = ::CreateWaitableTimerW(nullptr, FALSE, nullptr);
    }

    LARGE_INTEGER qpf = {};
    ::QueryPerformanceFrequency(&qpf);
    const double qpc_to_sec = 1.0 / static_cast<double>(qpf.QuadPart);
    const double qpc_to_ms = 1000.0 / static_cast<double>(qpf.QuadPart);

    LARGE_INTEGER last_qpc = {};
    ::QueryPerformanceCounter(&last_qpc);
    LONGLONG next_deadline_qpc = last_qpc.QuadPart;
    LONGLONG fps_window_start_qpc = last_qpc.QuadPart;
    LONGLONG last_status_push_qpc = last_qpc.QuadPart;
    int fps_frames = 0;
    int presented_frames = 0;
    int skipped_frames = 0;
    int deform_frames = 0;
    int status_push_tick = 0;
    bool was_minimized = false;
    bool prev_vts_active = false;
    langrig::ParamValues vts_fast_params;
    std::array<uint8_t, langrig::kParamCount> vts_fast_mask{};

    while (render_running.load(std::memory_order_acquire) &&
           !shutting_down.load(std::memory_order_acquire)) {
      const int want_cpu_tier = cpu_priority_tier.load(std::memory_order_relaxed);
      if (want_cpu_tier != applied_render_cpu_tier_) {
        ApplyThreadQoS(::GetCurrentThread(), want_cpu_tier, &render_mmcss_handle_);
        applied_render_cpu_tier_ = want_cpu_tier;
      }
      LARGE_INTEGER frame_start = {};
      ::QueryPerformanceCounter(&frame_start);

      // Exact wall-clock delta with ZERO positive floor! Flooring dt to 1e-5f caused
      // 3-5x animation speedup in Unlimited FPS mode whenever Zero-Submit Skip took <10us.
      const double raw_dt = (frame_start.QuadPart - last_qpc.QuadPart) * qpc_to_sec;
      last_qpc = frame_start;
      const float dt = static_cast<float>(std::clamp(raw_dt, 0.0, 0.05));

      const bool paused = render_paused.load(std::memory_order_relaxed);
      const bool minimized = (hwnd != nullptr && ::IsIconic(hwnd) != FALSE);
      const bool restored_from_min = (was_minimized && !minimized);
      was_minimized = minimized;

      bool hot_reloaded = false;
      bool obs_active = false;
      bool frame_submitted = false;
      int vts_hotkey = -1;
      std::string status_payload;

      {
        RenderLockGuard lock(engine_mutex, shutting_down);
        if (shutting_down.load(std::memory_order_acquire)) break;

        DrainPendingParamsLocked(dt);

        if (rig.CheckHotReload()) {
          hot_reloaded = true;
        }

        obs_active = (obs_cfg.spoutEnabled && spout_sender.IsActive()) || obs_window.IsOpen();
        const bool should_render_any = !paused && (!minimized || obs_active);

        if (vts.IsConnected()) {
          const bool vts_active =
              vts.SampleParametersFast(dt, vts_fast_params, vts_fast_mask, &vts_hotkey);
          if (vts_active || prev_vts_active) {
            if (vts_active) gaze_glide_active = false;
            rig.SetVtsParametersFast(vts_fast_params, vts_fast_mask, vts_active);
            prev_vts_active = vts_active;
          }
        } else if (prev_vts_active) {
          vts_fast_mask.fill(0);
          rig.SetVtsParametersFast(vts_fast_params, vts_fast_mask, false);
          prev_vts_active = false;
        }

        if (should_render_any) {
          if (restored_from_min || hot_reloaded) {
            stage_force_present = true;
          }
          frame_submitted = RenderOutputsLocked(
              dt, /*render_stage=*/!minimized, /*force_stage_present=*/restored_from_min || hot_reloaded);
        }

        LARGE_INTEGER after_render = {};
        ::QueryPerformanceCounter(&after_render);
        if (should_render_any) {
          fps_frames++;
          if (frame_submitted) {
            const float frame_ms = static_cast<float>(
                (after_render.QuadPart - frame_start.QuadPart) * qpc_to_ms);
            const float prev_ms = avg_render_ms.load(std::memory_order_relaxed);
            avg_render_ms.store(prev_ms * 0.85f + frame_ms * 0.15f,
                                std::memory_order_relaxed);
            presented_frames++;
          } else {
            skipped_frames++;
          }
          if (rig.LastFrameVisualChanged()) {
            deform_frames++;
          }
        }

        const double fps_elapsed =
            (after_render.QuadPart - fps_window_start_qpc) * qpc_to_sec;
        if (fps_elapsed >= 0.5) {
          const int total_win_frames = std::max(1, fps_frames);
          current_fps.store(
              should_render_any ? static_cast<float>(fps_frames / fps_elapsed) : 0.0f,
              std::memory_order_relaxed);
          const float pres_fps_val =
              should_render_any ? static_cast<float>(presented_frames / fps_elapsed) : 0.0f;
          presented_fps.store(pres_fps_val, std::memory_order_relaxed);
          deform_hz.store(
              should_render_any ? static_cast<float>(deform_frames / fps_elapsed) : 0.0f,
              std::memory_order_relaxed);
          window_skip_pct.store(
              should_render_any ? static_cast<float>((skipped_frames * 100.0) / total_win_frames) : 0.0f,
              std::memory_order_relaxed);
          const int g_ipc = gaze_ipc_counter.exchange(0, std::memory_order_relaxed);
          gaze_ipc_hz.store(static_cast<float>(g_ipc / fps_elapsed), std::memory_order_relaxed);
          gaze_glide_hz.store(static_cast<float>(gaze_glide_counter / fps_elapsed), std::memory_order_relaxed);
          gaze_glide_counter = 0;

          if (presented_frames == 0) {
            avg_gpu_ms.store(avg_gpu_ms.load(std::memory_order_relaxed) * 0.5f, std::memory_order_relaxed);
            avg_render_ms.store(avg_render_ms.load(std::memory_order_relaxed) * 0.5f, std::memory_order_relaxed);
            avg_deform_ms.store(avg_deform_ms.load(std::memory_order_relaxed) * 0.5f, std::memory_order_relaxed);
            avg_draw_ms.store(avg_draw_ms.load(std::memory_order_relaxed) * 0.5f, std::memory_order_relaxed);
            avg_present_ms.store(avg_present_ms.load(std::memory_order_relaxed) * 0.5f, std::memory_order_relaxed);
            smooth_pres_fps_ *= 0.5;
            gpu_util_pct.store(gpu_util_pct.load(std::memory_order_relaxed) * 0.5f, std::memory_order_relaxed);
          } else {
            // Smooth 1.5s rolling presented-FPS + 9-sample median GPU ms prevents brief 0.2s auto-blink
            // bursts and P8/P5 clock boundary transitions from creating erratic 1% <-> 11% sawtooth spikes!
            smooth_pres_fps_ = (smooth_pres_fps_ <= 0.1)
                ? static_cast<double>(pres_fps_val)
                : (smooth_pres_fps_ * 0.72 + static_cast<double>(pres_fps_val) * 0.28);
            const double raw_gpu_pct = std::clamp(
                (static_cast<double>(avg_gpu_ms.load(std::memory_order_relaxed)) * smooth_pres_fps_) / 10.0,
                0.0, 100.0);
            const float prev_gpu_pct = gpu_util_pct.load(std::memory_order_relaxed);
            const float smooth_gpu_pct = (prev_gpu_pct <= 0.01f)
                ? static_cast<float>(raw_gpu_pct)
                : static_cast<float>(prev_gpu_pct * 0.78 + raw_gpu_pct * 0.22);
            gpu_util_pct.store(smooth_gpu_pct, std::memory_order_relaxed);
          }
          gpu_busy_window_ms_ = 0.0;

          fps_frames = 0;
          presented_frames = 0;
          skipped_frames = 0;
          deform_frames = 0;
          fps_window_start_qpc = after_render.QuadPart;
        }

        const double push_elapsed =
            (after_render.QuadPart - last_status_push_qpc) * qpc_to_sec;
        if (hot_reloaded || restored_from_min || (!minimized && push_elapsed >= 0.75)) {
          last_status_push_qpc = after_render.QuadPart;
          const bool refresh_vram = hot_reloaded || restored_from_min || ((status_push_tick++ & 3) == 0);
          status_payload = BuildFullStatusJsonLocked(refresh_vram).dump();
        }
      }

      if (vts_hotkey > 0) {
        PostUiEvent("onVtsHotkey", flutter::EncodableValue(vts_hotkey));
      }
      if (hot_reloaded && !status_payload.empty()) {
        PostUiEvent("onHotReload", flutter::EncodableValue(status_payload));
      } else if (!status_payload.empty()) {
        PostUiEvent("onStatus", flutter::EncodableValue(status_payload));
      }

      // Precision frame pacing (zero busy-wait spin in capped FPS mode when high-res waitable timer is available)
      const int fps_cap = (paused || (minimized && !obs_active))
                              ? 15
                              : target_fps.load(std::memory_order_relaxed);
      if (fps_cap <= 0) {
        // Unlimited mode: when a frame was zero-submit skipped (no visual change), wait 0.4ms on
        // high-res timer instead of spinning 300k empty iterations/sec; active frames run uncapped!
        if (!frame_submitted && wait_timer && high_res_timer) {
          LARGE_INTEGER due = {};
          due.QuadPart = -4000LL;  // 0.4 ms
          ::SetWaitableTimer(wait_timer, &due, 0, nullptr, nullptr, FALSE);
          ::WaitForSingleObject(wait_timer, 5);
        } else {
          ::SwitchToThread();
        }
        LARGE_INTEGER now_qpc = {};
        ::QueryPerformanceCounter(&now_qpc);
        next_deadline_qpc = now_qpc.QuadPart;
        continue;
      }

      const LONGLONG period_qpc = static_cast<LONGLONG>(
          std::llround(static_cast<double>(qpf.QuadPart) /
                       static_cast<double>(fps_cap)));
      next_deadline_qpc += period_qpc;

      LARGE_INTEGER now_qpc = {};
      ::QueryPerformanceCounter(&now_qpc);

      // If we drifted more than 1 frame behind (e.g., 99%-GPU game spike or dialog), reset phase
      // cleanly instead of bursting back-to-back catch-up frames!
      if (next_deadline_qpc < now_qpc.QuadPart - period_qpc) {
        next_deadline_qpc = now_qpc.QuadPart + period_qpc;
      }

      const double remain_sec =
          (next_deadline_qpc - now_qpc.QuadPart) * qpc_to_sec;
      if (wait_timer && high_res_timer) {
        // High-res timer wakes within ~0.1-0.3ms with ZERO CPU spin-wait; cumulative deadline
        // keeps long-term average FPS locked cleanly at target_fps!
        if (remain_sec > 0.00015) {
          LARGE_INTEGER due = {};
          due.QuadPart = -static_cast<LONGLONG>(remain_sec * 10000000.0);
          if (due.QuadPart < 0) {
            ::SetWaitableTimer(wait_timer, &due, 0, nullptr, nullptr, FALSE);
            ::WaitForSingleObject(wait_timer, 120);
          }
        }
      } else {
        if (remain_sec > 0.0012 && wait_timer) {
          const double sleep_sec = remain_sec - 0.0008;
          LARGE_INTEGER due = {};
          due.QuadPart = -static_cast<LONGLONG>(sleep_sec * 10000000.0);
          if (due.QuadPart < 0) {
            ::SetWaitableTimer(wait_timer, &due, 0, nullptr, nullptr, FALSE);
            ::WaitForSingleObject(wait_timer, 120);
          }
        }
        while (render_running.load(std::memory_order_acquire) &&
               !shutting_down.load(std::memory_order_acquire)) {
          ::QueryPerformanceCounter(&now_qpc);
          if (now_qpc.QuadPart >= next_deadline_qpc) break;
          _mm_pause();
        }
      }
    }

    if (render_mmcss_handle_) {
      ApplyThreadQoS(::GetCurrentThread(), 1, &render_mmcss_handle_);
    }
    if (wait_timer) {
      ::CloseHandle(wait_timer);
    }
    if (!high_res_timer) {
      ::timeEndPeriod(1);
    }
    ::CoUninitialize();
  }

  void StartRenderThread() {
    if (render_running.exchange(true)) return;
    render_thread = std::thread([this]() { RenderLoop(); });
  }

  void StopRenderThread() {
    render_running.store(false, std::memory_order_release);
    engine_mutex.WakeAll();
    if (render_thread.joinable()) {
      render_thread.join();
    }
  }

  bool EnsureInitialized(uint32_t w, uint32_t h) {
    if (d3d_device) {
      ResizeSurfaces(w, h);
      return texture_id >= 0;
    }

    {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      if (!CreateD3D11Device(preferred_adapter.Get(), d3d_device, d3d_context)) {
        return false;
      }
      CacheAdapterInfoLocked();
      InitGpuTimersLocked();
      ApplyGpuPriorityLocked();
      const fs::path exe_dir = GetExecutableDirectory();
      if (!rig.Initialize(d3d_device.Get(), d3d_context.Get(),
                          exe_dir.wstring(), w, h)) {
        return false;
      }
      view_cfg.transparentBg = true;
      view_cfg.zoom = 1.02f;
      rig.SetViewConfig(view_cfg);
      rig.AutoDiscoverAndLoadModel();

      {
        std::lock_guard<std::mutex> slock(surface_mutex);
        if (!CreateSharedSurfacesLocked(w, h)) return false;
      }

      obs_window.SetOnClosedCallback([this]() {
        std::string payload;
        {
          std::lock_guard<PriorityEngineMutex> elock(engine_mutex);
          obs_cfg.cleanWindowOpen = false;
          const uint32_t obsW = spout_sender.IsActive() ? obs_cfg.width : 0u;
          const uint32_t obsH = spout_sender.IsActive() ? obs_cfg.height : 0u;
          rig.ReleaseUnusedAuxTargets(target_width, target_height, obsW, obsH);
          payload = BuildFullStatusJsonLocked().dump();
        }
        PostUiEvent("onStatus", flutter::EncodableValue(payload));
      });
    }

    texture_variant = std::make_unique<flutter::TextureVariant>(
        flutter::GpuSurfaceTexture(
            kFlutterDesktopGpuSurfaceTypeDxgiSharedHandle,
            [this](size_t /*req_w*/,
                   size_t /*req_h*/) -> const FlutterDesktopGpuSurfaceDescriptor* {
              std::lock_guard<std::mutex> lock(surface_mutex);
              if (shutting_down.load(std::memory_order_acquire)) return nullptr;
              const auto& s = shared_surface;
              if (!s.texture || !s.shared_handle || s.width == 0 ||
                  s.height == 0) {
                return nullptr;
              }
              auto* holder = new GpuDescriptorHolder();
              holder->keep_alive = s.texture;
              holder->descriptor.struct_size =
                  sizeof(FlutterDesktopGpuSurfaceDescriptor);
              holder->descriptor.handle = s.shared_handle;
              holder->descriptor.width = s.width;
              holder->descriptor.height = s.height;
              holder->descriptor.visible_width = s.width;
              holder->descriptor.visible_height = s.height;
              holder->descriptor.format = kFlutterDesktopPixelFormatBGRA8888;
              holder->descriptor.release_context = holder;
              holder->descriptor.release_callback = ReleaseGpuDescriptor;
              return &holder->descriptor;
            }));

    texture_id = texture_registrar->RegisterTexture(texture_variant.get());
    if (texture_id < 0) return false;

    {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      RenderOutputsLocked(1.0f / 60.0f);
    }

    StartRenderThread();
    return true;
  }

  void ResizeSurfaces(uint32_t w, uint32_t h) {
    w = std::clamp(w, 64u, 4096u);
    h = std::clamp(h, 64u, 4096u);
    std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
    if (w == target_width && h == target_height && shared_surface.texture) return;
    {
      std::lock_guard<std::mutex> slock(surface_mutex);
      CreateSharedSurfacesLocked(w, h);
    }
    rig.OnResize(w, h);
    const uint32_t obsW = (spout_sender.IsActive() || obs_window.IsOpen()) ? obs_cfg.width : 0u;
    const uint32_t obsH = (spout_sender.IsActive() || obs_window.IsOpen()) ? obs_cfg.height : 0u;
    rig.ReleaseUnusedAuxTargets(target_width, target_height, obsW, obsH);
    RenderOutputsLocked(1.0f / 60.0f);
  }

  void ApplyObsStateLocked() {
    if (!d3d_device) return;
    if (obs_cfg.spoutEnabled) {
      if (!spout_sender.Start(d3d_device.Get(), obs_cfg.spoutSenderName,
                              obs_cfg.width, obs_cfg.height)) {
        obs_cfg.spoutEnabled = false;
      }
    } else if (spout_sender.IsActive()) {
      spout_sender.Stop();
    }

    const bool win_transparent = (obs_cfg.backdrop == "transparent");
    if (obs_cfg.cleanWindowOpen) {
      if (!obs_window.IsOpen()) {
        if (!obs_window.Open(d3d_device.Get(), obs_cfg.width, obs_cfg.height,
                             win_transparent, obs_cfg.alwaysOnTop,
                             obs_cfg.clickThrough)) {
          obs_cfg.cleanWindowOpen = false;
        }
      } else {
        obs_window.UpdateConfig(d3d_device.Get(), obs_cfg.width, obs_cfg.height,
                                win_transparent, obs_cfg.alwaysOnTop,
                                obs_cfg.clickThrough);
      }
    } else if (obs_window.IsOpen()) {
      obs_window.Close();
    }

    // Reclaim any stale 4K/old-resolution aux/PostFX/static-band RTs immediately on OBS state/size change!
    const uint32_t obsW = (spout_sender.IsActive() || obs_window.IsOpen()) ? obs_cfg.width : 0u;
    const uint32_t obsH = (spout_sender.IsActive() || obs_window.IsOpen()) ? obs_cfg.height : 0u;
    rig.ReleaseUnusedAuxTargets(target_width, target_height, obsW, obsH);
    stage_force_present = true;
  }

  void HandleMethodCall(
      const flutter::MethodCall<flutter::EncodableValue>& call,
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result) {
    const std::string& method = call.method_name();
    const auto* args = std::get_if<flutter::EncodableMap>(call.arguments());

    if (method == "initTexture") {
      const uint32_t w = static_cast<uint32_t>(
          std::max(64, GetMapInt(args, "width", 768)));
      const uint32_t h = static_cast<uint32_t>(
          std::max(64, GetMapInt(args, "height", 960)));
      if (!EnsureInitialized(w, h)) {
        result->Error("D3D11_INIT_FAILED",
                      "Failed to initialize LangRig Direct3D 11 shared texture");
        return;
      }
      result->Success(flutter::EncodableValue(texture_id));
      return;
    }

    if (method == "resizeTexture") {
      const uint32_t w = static_cast<uint32_t>(
          std::max(64, GetMapInt(args, "width", 768)));
      const uint32_t h = static_cast<uint32_t>(
          std::max(64, GetMapInt(args, "height", 960)));
      if (d3d_device && !native_stage.IsActive()) {
        ResizeSurfaces(w, h);
      }
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "setStageViewport") {
      const int x = GetMapInt(args, "x", 0);
      const int y = GetMapInt(args, "y", 0);
      const uint32_t w = static_cast<uint32_t>(std::clamp(GetMapInt(args, "width", 768), 64, 4096));
      const uint32_t h = static_cast<uint32_t>(std::clamp(GetMapInt(args, "height", 960), 64, 4096));
      const bool visible = GetMapBool(args, "visible", true);
      const bool dark = GetMapBool(args, "darkTheme", false);

      if (d3d_device && hwnd && ::IsWindow(hwnd)) {
        if (visible) {
          bool created = false;
          const bool was_active = native_stage.IsActive();
          {
            std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
            stage_dark_theme = dark;
            created = native_stage.EnsureCreated(
                hwnd, flutter_view_hwnd, d3d_device.Get(), x, y, w, h);
            if (created) {
              // Render first frame into DirectComposition swap chain BEFORE committing SetContent
              // so revealing or resizing the stage never shows a blank/stale frame!
              native_stage.SetPendingSize(w, h);
              stage_force_present = true;
              rig.MarkVisualDirty();
              RenderOutputsLocked(0.0f, /*render_stage=*/true, /*force_stage_present=*/true,
                                  /*allow_native_stage=*/true, /*allow_hidden_native=*/!was_active);
            }
          }
          if (created) {
            native_stage.SetGeometry(x, y, w, h, true);
            // Release unused Flutter shared surfaces while DComp SwapChain owns presentation (~9.4MB saved!)
            if (shared_surface.texture) {
              std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
              ReleaseFlutterSharedSurfacesLocked();
              rig.TrimDxgiDevice();
            }
          }
        } else {
          // Seamless fallback to Flutter Texture BEFORE hiding DirectComposition visual (zero black flash!)
          {
            std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
            stage_dark_theme = dark;
            if (!shared_surface.texture || shared_surface.width != w || shared_surface.height != h) {
              std::lock_guard<std::mutex> slock(surface_mutex);
              CreateSharedSurfacesLocked(w, h);
            }
            stage_force_present = true;
            rig.MarkVisualDirty();
            RenderOutputsLocked(0.0f, /*render_stage=*/true, /*force_stage_present=*/true, /*allow_native_stage=*/false);
          }
          native_stage.SetGeometry(x, y, w, h, false);
        }
      }
      result->Success(flutter::EncodableValue(native_stage.IsActive()));
      return;
    }

    if (method == "getStatus") {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      result->Success(flutter::EncodableValue(BuildFullStatusJsonLocked().dump()));
      return;
    }

    if (method == "getRigJson") {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      result->Success(flutter::EncodableValue(rig.GetRigJson().dump()));
      return;
    }

    if (method == "loadModel") {
      const std::string path_utf8 = GetMapString(args, "path");
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      std::string err;
      const bool ok =
          !path_utf8.empty() && rig.LoadModelFromFile(fs::u8path(path_utf8), &err);
      if (ok) RenderOutputsLocked(1.0f / 60.0f);
      json res = {{"ok", ok}, {"error", err}, {"status", BuildFullStatusJsonLocked()}};
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    auto ShowMultiModelPicker = [&](const wchar_t* title) -> std::optional<fs::path> {
      ComPtr<IFileOpenDialog> dlg;
      if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr,
                                  CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) ||
          !dlg) {
        return std::nullopt;
      }
      COMDLG_FILTERSPEC filters[] = {
          {L"All Supported Models (*.l2rig.json;*.model3.json;*.moc3;*.json;*.atlas;*.psd)",
           L"*.l2rig.json;*.model3.json;*.moc3;*.json;*.atlas;*.psd"},
          {L"LangRig Character Model (*.l2rig.json)", L"*.l2rig.json"},
          {L"Live2D Cubism (*.model3.json;*.moc3)", L"*.model3.json;*.moc3"},
          {L"Spine Skeleton (*.json;*.atlas)", L"*.json;*.atlas"},
          {L"Photoshop Character PSD (*.psd)", L"*.psd"},
          {L"All Files (*.*)", L"*.*"},
      };
      dlg->SetFileTypes(ARRAYSIZE(filters), filters);
      dlg->SetTitle(title);
      if (SUCCEEDED(dlg->Show(hwnd))) {
        ComPtr<IShellItem> item;
        if (SUCCEEDED(dlg->GetResult(&item)) && item) {
          PWSTR file_path = nullptr;
          if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &file_path)) &&
              file_path) {
            fs::path p(file_path);
            CoTaskMemFree(file_path);
            return p;
          }
        }
      }
      return std::nullopt;
    };

    if (method == "pickModelFile") {
      const std::string title_u8 = GetMapString(
          args, "title",
          "打开或导入模型 (.l2rig.json / .moc3 / .model3.json / Spine / .psd)");
      std::wstring title_w;
      {
        int n = MultiByteToWideChar(CP_UTF8, 0, title_u8.data(),
                                    static_cast<int>(title_u8.size()), nullptr, 0);
        if (n > 0) {
          title_w.resize(static_cast<size_t>(n));
          MultiByteToWideChar(CP_UTF8, 0, title_u8.data(),
                              static_cast<int>(title_u8.size()), title_w.data(), n);
        }
      }
      auto picked = ShowMultiModelPicker(
          title_w.empty() ? L"打开或导入模型" : title_w.c_str());
      if (picked.has_value()) {
        const auto u8 = picked->u8string();
        json res = {
            {"ok", true},
            {"cancelled", false},
            {"path", std::string(u8.begin(), u8.end())},
        };
        result->Success(flutter::EncodableValue(res.dump()));
        return;
      }
      result->Success(flutter::EncodableValue(
          json{{"ok", false}, {"cancelled", true}}.dump()));
      return;
    }

    if (method == "pickDirectory") {
      ComPtr<IFileOpenDialog> dlg;
      if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr,
                                  CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) ||
          !dlg) {
        result->Success(flutter::EncodableValue(
            json{{"ok", false}, {"cancelled", true}, {"error", "DIALOG_FAILED"}}
                .dump()));
        return;
      }
      DWORD opts = 0;
      if (SUCCEEDED(dlg->GetOptions(&opts))) {
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST);
      }
      const std::string title_u8 = GetMapString(args, "title", "选择模型输出目录");
      std::wstring title_w;
      {
        int n = MultiByteToWideChar(CP_UTF8, 0, title_u8.data(),
                                    static_cast<int>(title_u8.size()), nullptr, 0);
        if (n > 0) {
          title_w.resize(static_cast<size_t>(n));
          MultiByteToWideChar(CP_UTF8, 0, title_u8.data(),
                              static_cast<int>(title_u8.size()), title_w.data(), n);
        }
      }
      dlg->SetTitle(title_w.empty() ? L"选择输出目录" : title_w.c_str());
      if (SUCCEEDED(dlg->Show(hwnd))) {
        ComPtr<IShellItem> item;
        if (SUCCEEDED(dlg->GetResult(&item)) && item) {
          PWSTR dir_path = nullptr;
          if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &dir_path)) &&
              dir_path) {
            fs::path p(dir_path);
            CoTaskMemFree(dir_path);
            const auto u8 = p.u8string();
            json res = {
                {"ok", true},
                {"cancelled", false},
                {"path", std::string(u8.begin(), u8.end())},
            };
            result->Success(flutter::EncodableValue(res.dump()));
            return;
          }
        }
      }
      result->Success(flutter::EncodableValue(
          json{{"ok", false}, {"cancelled", true}}.dump()));
      return;
    }

    if (method == "openInExplorer") {
      const std::string path_u8 = GetMapString(args, "path");
      if (path_u8.empty()) {
        result->Success(flutter::EncodableValue(false));
        return;
      }
      fs::path target = fs::u8path(path_u8);
      std::error_code ec;
      if (fs::is_directory(target, ec)) {
        ::ShellExecuteW(hwnd, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      } else {
        std::wstring param = L"/select,\"" + target.wstring() + L"\"";
        ::ShellExecuteW(hwnd, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
      }
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "openModelDialog") {
      // Never hold engine_mutex while modal OS file dialog is displayed!
      auto picked = ShowMultiModelPicker(
          L"打开或导入模型 (.l2rig.json / .moc3 / .model3.json / Spine / .psd)");
      if (picked.has_value()) {
        const auto u8 = picked->u8string();
        std::string path_str(u8.begin(), u8.end());
        std::string lower = path_str;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const bool is_langrig =
            lower.size() >= 11 &&
            lower.compare(lower.size() - 11, 11, ".l2rig.json") == 0;
        if (!is_langrig) {
          json res = {
              {"ok", true},
              {"cancelled", false},
              {"needsImport", true},
              {"path", path_str},
          };
          result->Success(flutter::EncodableValue(res.dump()));
          return;
        }
        std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
        std::string err;
        const bool ok = rig.LoadModelFromFile(*picked, &err);
        if (ok) RenderOutputsLocked(1.0f / 60.0f);
        json res = {
            {"ok", ok},
            {"cancelled", false},
            {"needsImport", false},
            {"path", path_str},
            {"error", err},
            {"status", BuildFullStatusJsonLocked()},
        };
        result->Success(flutter::EncodableValue(res.dump()));
        return;
      }
      result->Success(flutter::EncodableValue(
          json{{"ok", false}, {"cancelled", true}}.dump()));
      return;
    }

    if (method == "reloadModel") {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      std::string err;
      const bool ok = rig.ReloadCurrentModel(&err);
      if (ok) RenderOutputsLocked(1.0f / 60.0f);
      json res = {{"ok", ok}, {"error", err}, {"status", BuildFullStatusJsonLocked()}};
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    if (method == "rebuildPartsCache") {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      std::string err;
      const bool ok = rig.RebuildPartsCache(&err);
      if (ok) RenderOutputsLocked(1.0f / 60.0f);
      json res = {{"ok", ok}, {"error", err}, {"status", BuildFullStatusJsonLocked()}};
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    if (method == "saveRig") {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      std::string err;
      const bool ok = rig.SaveRigToDisk(&err);
      json res = {{"ok", ok}, {"error", err}};
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    if (method == "patchRig") {
      const std::string dot_path = GetMapString(args, "path");
      const std::string val_json_str = GetMapString(args, "valueJson", "null");
      const bool save = GetMapBool(args, "save", false);
      json val = json::parse(val_json_str, nullptr, false);
      if (val.is_discarded()) {
        val = val_json_str;
      }
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      std::string err;
      const bool ok = rig.PatchRigDotPath(dot_path, val, save, &err);
      if (ok) RenderOutputsLocked(1.0f / 60.0f);
      json res = {{"ok", ok}, {"error", err}, {"status", BuildFullStatusJsonLocked()}};
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    if (method == "setGazeParams") {
      // Zero-JSON, zero-engine_mutex-contention fast path for 60Hz mouse gaze!
      const float ax = static_cast<float>(GetMapDouble(args, "angleX", 0.0));
      const float ay = static_cast<float>(GetMapDouble(args, "angleY", 0.0));
      const float ex = static_cast<float>(GetMapDouble(args, "eyeBallX", 0.0));
      const float ey = static_cast<float>(GetMapDouble(args, "eyeBallY", 0.0));
      {
        std::lock_guard<std::mutex> lk(pending_params_mutex);
        pending_gaze_ax = ax;
        pending_gaze_ay = ay;
        pending_gaze_ex = ex;
        pending_gaze_ey = ey;
        pending_gaze_dirty = true;
      }
      gaze_ipc_counter.fetch_add(1, std::memory_order_relaxed);
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "setParams") {
      const std::string params_str = GetMapString(args, "paramsJson", "{}");
      const bool reset_others = GetMapBool(args, "resetOthers", false);
      json pj = json::parse(params_str, nullptr, false);
      if (pj.is_object()) {
        std::lock_guard<std::mutex> lk(pending_params_mutex);
        if (reset_others) {
          pending_params_map.clear();
          pending_params_reset = true;
          pending_gaze_dirty = false;
        }
        for (auto it = pj.begin(); it != pj.end(); ++it) {
          if (it.value().is_number()) {
            pending_params_map[it.key()] = it.value().get<float>();
          }
        }
        pending_params_dirty = true;
      }
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "setExpression") {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      DrainPendingParamsLocked();
      rig.SetExpression(GetMapString(args, "id", "default"));
      stage_force_present = true;
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "toggleExpression") {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      DrainPendingParamsLocked();
      rig.ToggleExpression(GetMapString(args, "id", "default"));
      stage_force_present = true;
      result->Success(flutter::EncodableValue(BuildFullStatusJsonLocked(false).dump()));
      return;
    }

    if (method == "controlMotion") {
      const std::string cmd_str = GetMapString(args, "motionJson", "{}");
      json j = json::parse(cmd_str, nullptr, false);
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      std::string err;
      const bool ok = j.is_object() ? rig.ControlMotionJson(j, &err) : false;
      if (ok) stage_force_present = true;
      json res = {
          {"ok", ok},
          {"error", err},
          {"motion", rig.GetMotionStatusJson()},
      };
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    if (method == "triggerEarTwitch") {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      rig.TriggerEarTwitch(
          GetMapString(args, "side", "both"),
          static_cast<float>(GetMapDouble(args, "strength", 1.0)));
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "triggerTailWag") {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      rig.TriggerTailWag(
          static_cast<float>(GetMapDouble(args, "strength", 1.0)));
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "setParts") {
      const std::string parts_str = GetMapString(args, "partsJson", "{}");
      json pj = json::parse(parts_str, nullptr, false);
      if (pj.is_object()) {
        std::unordered_map<std::string, langrig::PartPatch> patch;
        for (auto it = pj.begin(); it != pj.end(); ++it) {
          if (!it.value().is_object()) continue;
          langrig::PartPatch pp;
          if (it.value().contains("visible") && it.value()["visible"].is_boolean()) {
            pp.visible = it.value()["visible"].get<bool>();
          }
          if (it.value().contains("opacity") && it.value()["opacity"].is_number()) {
            pp.opacity = it.value()["opacity"].get<float>();
          }
          if (it.value().contains("blendMode") && it.value()["blendMode"].is_string()) {
            if (auto bm = langrig::LayerBlendModeFromString(it.value()["blendMode"].get<std::string>())) {
              pp.blendMode = *bm;
            }
          }
          patch[it.key()] = pp;
        }
        std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
        rig.SetPartPatch(patch);
      }
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "setPhysicsConfig") {
      const std::string cfg_str = GetMapString(args, "configJson", "{}");
      json j = json::parse(cfg_str, nullptr, false);
      if (j.is_object()) {
        langrig::PhysicsConfig pc;
        pc.enabled = j.value("enabled", true);
        pc.hairStiffness = j.value("hairStiffness", 1.0f);
        pc.hairDamping = j.value("hairDamping", 0.72f);
        pc.eyeJellyIntensity = j.value("eyeJellyIntensity", 1.0f);
        pc.clothIntensity = j.value("clothIntensity", 1.15f);
        pc.earBounce = j.value("earBounce", 1.1f);
        pc.bustIntensity = j.value("bustIntensity", 1.0f);
        pc.bustSoftness = j.value("bustSoftness", 1.0f);
        pc.breathEnabled = j.value("breathEnabled", true);
        pc.breathSpeed = j.value("breathSpeed", 1.0f);
        pc.breathAmp = j.value("breathAmp", 1.0f);
        pc.autoBlink = j.value("autoBlink", true);
        pc.blinkInterval = j.value("blinkInterval", 3.4f);
        pc.ledPulse = j.value("ledPulse", true);
        pc.dragPhysicsStrength = std::clamp(j.value("dragPhysicsStrength", 1.0f), 0.0f, 2.5f);
        std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
        rig.SetPhysicsConfig(pc);
      }
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "resetPhysics") {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      rig.ResetPhysics();
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "setTargetFps") {
      const int fps = SanitizeTargetFps(GetMapInt(args, "fps", 60));
      target_fps.store(fps, std::memory_order_relaxed);
      result->Success(flutter::EncodableValue(fps));
      return;
    }

    if (method == "setViewConfig") {
      const std::string view_str = GetMapString(args, "viewJson", "{}");
      json j = json::parse(view_str, nullptr, false);
      if (j.is_object()) {
        std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
        view_cfg.zoom = j.value("zoom", view_cfg.zoom);
        view_cfg.panX = j.value("panX", view_cfg.panX);
        view_cfg.panY = j.value("panY", view_cfg.panY);
        view_cfg.transparentBg = j.value("transparent", view_cfg.transparentBg);
        view_cfg.showMeshWireframe =
            j.value("showMeshWireframe", view_cfg.showMeshWireframe);
        view_cfg.showSkeletonOverlay =
            j.value("showSkeletonOverlay", view_cfg.showSkeletonOverlay);
        view_cfg.head9AxisEnabled =
            j.value("head9AxisEnabled", view_cfg.head9AxisEnabled);
        view_cfg.renderPaused = j.value("renderPaused", view_cfg.renderPaused);
        view_cfg.bakeCoMovingStacks =
            j.value("bakeCoMovingStacks", view_cfg.bakeCoMovingStacks);
        if (j.contains("staticCacheTier") && j["staticCacheTier"].is_number()) {
          view_cfg.staticCacheTier = std::clamp(j["staticCacheTier"].get<int>(), 0, 2);
          view_cfg.staticCacheEnabled = (view_cfg.staticCacheTier > 0);
        } else if (j.contains("staticCacheEnabled") && j["staticCacheEnabled"].is_boolean()) {
          view_cfg.staticCacheEnabled = j["staticCacheEnabled"].get<bool>();
          view_cfg.staticCacheTier = view_cfg.staticCacheEnabled
                                         ? (view_cfg.staticCacheTier > 0 ? view_cfg.staticCacheTier : 1)
                                         : 0;
        }
        if (j.contains("partialDeformTier") && j["partialDeformTier"].is_number()) {
          view_cfg.partialDeformTier = std::clamp(j["partialDeformTier"].get<int>(), 0, 2);
        }
        if (j.contains("zeroSubmitSkip") && j["zeroSubmitSkip"].is_boolean()) {
          view_cfg.zeroSubmitSkip = j["zeroSubmitSkip"].get<bool>();
          zero_submit_skip.store(view_cfg.zeroSubmitSkip, std::memory_order_relaxed);
        }
        if (j.contains("deformThreads") && j["deformThreads"].is_number()) {
          view_cfg.deformThreads = std::clamp(j["deformThreads"].get<int>(), 0, 8);
        }
        if (j.contains("trackingOptTier") && j["trackingOptTier"].is_number()) {
          const int tTier = std::clamp(j["trackingOptTier"].get<int>(), 0, 2);
          tracking_opt_tier.store(tTier, std::memory_order_relaxed);
          vts.SetAdaptiveTier(tTier);
        }
        if (j.contains("cpuPriority") && j["cpuPriority"].is_number()) {
          cpu_priority_tier.store(std::clamp(j["cpuPriority"].get<int>(), 0, 2),
                                  std::memory_order_relaxed);
        }
        if (j.contains("gpuPriority") && j["gpuPriority"].is_number()) {
          gpu_priority_tier.store(std::clamp(j["gpuPriority"].get<int>(), 0, 2),
                                  std::memory_order_relaxed);
          ApplyGpuPriorityLocked();
        }
        if (j.contains("resourceProfile") && j["resourceProfile"].is_string()) {
          resource_profile = j["resourceProfile"].get<std::string>();
        }
        if (j.contains("renderScale") && j["renderScale"].is_number()) {
          const float rs = std::clamp(j["renderScale"].get<float>(), 0.5f, 1.0f);
          stage_render_scale.store(rs, std::memory_order_relaxed);
          native_stage.SetRenderScale(rs);
          stage_force_present = true;
        }
        render_paused.store(view_cfg.renderPaused, std::memory_order_relaxed);
        if (j.contains("bgHex") && j["bgHex"].is_string()) {
          ParseHexColorRgb(j["bgHex"].get<std::string>(), view_cfg.bgR,
                           view_cfg.bgG, view_cfg.bgB);
        }
        if (j.contains("targetFps") && j["targetFps"].is_number()) {
          target_fps.store(SanitizeTargetFps(j["targetFps"].get<int>()),
                           std::memory_order_relaxed);
        }
        if (j.contains("maxTextureSize") && j["maxTextureSize"].is_number()) {
          const int rawMax = j["maxTextureSize"].get<int>();
          view_cfg.maxTextureSize = rawMax <= 0
                                        ? 0u
                                        : static_cast<uint32_t>(std::clamp(rawMax, 256, 16384));
        }
        rig.SetViewConfig(view_cfg);
      }
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "getPostFxStatus") {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      result->Success(flutter::EncodableValue(rig.GetPostFxStatusJson().dump()));
      return;
    }

    if (method == "getSkeleton") {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      result->Success(flutter::EncodableValue(rig.GetSkeletonStatusJson().dump()));
      return;
    }

    if (method == "patchSkeleton") {
      const std::string patch_str = GetMapString(args, "patchJson", "{}");
      json j = json::parse(patch_str, nullptr, false);
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      std::string err;
      const bool ok = j.is_object() ? rig.PatchSkeletonJson(j, &err) : false;
      if (ok) stage_force_present = true;
      json res = {
          {"ok", ok},
          {"error", err},
          {"skeleton", rig.GetSkeletonStatusJson()},
      };
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    if (method == "controlClip") {
      const std::string clip_str = GetMapString(args, "clipJson", "{}");
      json j = json::parse(clip_str, nullptr, false);
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      std::string err;
      const bool ok = j.is_object() ? rig.ControlClipJson(j, &err) : false;
      if (ok) stage_force_present = true;
      json res = {
          {"ok", ok},
          {"error", err},
          {"skeleton", rig.GetSkeletonStatusJson()},
      };
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    if (method == "setPostFxConfig") {
      const std::string cfg_str = GetMapString(args, "configJson", "{}");
      json j = json::parse(cfg_str, nullptr, false);
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      std::string err;
      const bool ok = j.is_object() ? rig.PatchPostFxJson(j, &err) : false;
      json res = {
          {"ok", ok},
          {"error", err},
          {"postFx", rig.GetPostFxStatusJson()},
      };
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    if (method == "openShaderDialog") {
      ComPtr<IFileOpenDialog> dlg;
      if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr,
                                  CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) ||
          !dlg) {
        result->Success(flutter::EncodableValue(
            json{{"ok", false}, {"cancelled", true}, {"error", "DIALOG_FAILED"}}
                .dump()));
        return;
      }
      COMDLG_FILTERSPEC filters[] = {
          {L"HLSL Pixel Shader (*.hlsl)", L"*.hlsl"},
          {L"All Files (*.*)", L"*.*"},
      };
      dlg->SetFileTypes(ARRAYSIZE(filters), filters);
      dlg->SetTitle(L"加载自定义 HLSL 着色器 (.hlsl)");
      if (SUCCEEDED(dlg->Show(hwnd))) {
        ComPtr<IShellItem> item;
        if (SUCCEEDED(dlg->GetResult(&item)) && item) {
          PWSTR file_path = nullptr;
          if (SUCCEEDED(
                  item->GetDisplayName(SIGDN_FILESYSPATH, &file_path)) &&
              file_path) {
            fs::path p(file_path);
            CoTaskMemFree(file_path);
            const auto u8 = p.u8string();
            const std::string pStr(u8.begin(), u8.end());
            std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
            std::string err;
            json patch = {
                {"customShaderPath", pStr},
                {"preset", "custom"},
                {"enabled", true},
            };
            const bool ok = rig.PatchPostFxJson(patch, &err);
            json res = {
                {"ok", ok},
                {"cancelled", false},
                {"error", err},
                {"postFx", rig.GetPostFxStatusJson()},
            };
            result->Success(flutter::EncodableValue(res.dump()));
            return;
          }
        }
      }
      result->Success(flutter::EncodableValue(
          json{{"ok", false}, {"cancelled", true}}.dump()));
      return;
    }

    if (method == "setObsConfig") {
      const std::string cfg_str = GetMapString(args, "configJson", "{}");
      json j = json::parse(cfg_str, nullptr, false);
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      if (j.is_object()) {
        if (j.contains("spoutEnabled") && j["spoutEnabled"].is_boolean()) {
          obs_cfg.spoutEnabled = j["spoutEnabled"].get<bool>();
        }
        if (j.contains("spoutSenderName") && j["spoutSenderName"].is_string()) {
          const std::string n = j["spoutSenderName"].get<std::string>();
          if (!n.empty()) obs_cfg.spoutSenderName = n;
        }
        if (j.contains("cleanWindowOpen") && j["cleanWindowOpen"].is_boolean()) {
          obs_cfg.cleanWindowOpen = j["cleanWindowOpen"].get<bool>();
        }
        if (j.contains("width") && j["width"].is_number()) {
          obs_cfg.width = std::clamp<uint32_t>(j["width"].get<uint32_t>(), 160u, 3840u);
        }
        if (j.contains("height") && j["height"].is_number()) {
          obs_cfg.height = std::clamp<uint32_t>(j["height"].get<uint32_t>(), 160u, 2160u);
        }
        if (j.contains("backdrop") && j["backdrop"].is_string()) {
          obs_cfg.backdrop = j["backdrop"].get<std::string>();
        }
        if (j.contains("alwaysOnTop") && j["alwaysOnTop"].is_boolean()) {
          obs_cfg.alwaysOnTop = j["alwaysOnTop"].get<bool>();
        }
        if (j.contains("clickThrough") && j["clickThrough"].is_boolean()) {
          obs_cfg.clickThrough = j["clickThrough"].get<bool>();
        }
        if (j.contains("followStudioView") && j["followStudioView"].is_boolean()) {
          obs_cfg.followStudioView = j["followStudioView"].get<bool>();
        }
        if (j.contains("zoom") && j["zoom"].is_number()) {
          obs_cfg.zoom = std::clamp(j["zoom"].get<float>(), 0.35f, 3.0f);
        }
        if (j.contains("panX") && j["panX"].is_number()) {
          obs_cfg.panX = std::clamp(j["panX"].get<float>(), -1.5f, 1.5f);
        }
        if (j.contains("panY") && j["panY"].is_number()) {
          obs_cfg.panY = std::clamp(j["panY"].get<float>(), -1.5f, 1.5f);
        }
        ApplyObsStateLocked();
      }
      result->Success(flutter::EncodableValue(
          json{{"ok", true}, {"obs", BuildObsStatusJsonLocked()}}.dump()));
      return;
    }

    if (method == "setSpoutEnabled") {
      const bool enabled = GetMapBool(args, "enabled", false);
      const std::string sender_name = GetMapString(args, "senderName");
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      obs_cfg.spoutEnabled = enabled;
      if (!sender_name.empty()) obs_cfg.spoutSenderName = sender_name;
      ApplyObsStateLocked();
      result->Success(flutter::EncodableValue(
          json{{"ok", true}, {"obs", BuildObsStatusJsonLocked()}}.dump()));
      return;
    }

    if (method == "openObsWindow") {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      obs_cfg.cleanWindowOpen = true;
      ApplyObsStateLocked();
      result->Success(flutter::EncodableValue(
          json{{"ok", obs_window.IsOpen()}, {"obs", BuildObsStatusJsonLocked()}}.dump()));
      return;
    }

    if (method == "closeObsWindow") {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      obs_cfg.cleanWindowOpen = false;
      ApplyObsStateLocked();
      result->Success(flutter::EncodableValue(
          json{{"ok", true}, {"obs", BuildObsStatusJsonLocked()}}.dump()));
      return;
    }

    if (method == "captureObsFramePng") {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      DrainPendingParamsLocked();
      const uint32_t w = static_cast<uint32_t>(
          std::clamp(GetMapInt(args, "width", static_cast<int>(obs_cfg.width)),
                     64, 2560));
      const uint32_t h = static_cast<uint32_t>(
          std::clamp(GetMapInt(args, "height", static_cast<int>(obs_cfg.height)),
                     64, 2560));
      langrig::ViewConfig ov = BuildObsViewConfigLocked();
      const std::string bg_override = GetMapString(args, "backdrop");
      if (!bg_override.empty()) {
        ApplyBackdropToView(bg_override, ov);
      }
      std::vector<uint8_t> png_bytes;
      if (!rig.CaptureCurrentFramePng(ov, w, h, png_bytes)) {
        result->Success(flutter::EncodableValue(std::vector<uint8_t>{}));
        return;
      }
      result->Success(flutter::EncodableValue(std::move(png_bytes)));
      return;
    }

    if (method == "vtsConnect") {
      const std::string ip = GetMapString(args, "ip");
      const uint16_t port = static_cast<uint16_t>(
          std::clamp(GetMapInt(args, "port", 21412), 1, 65535));
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      std::string err;
      const bool ok = vts.Connect(ip, port, &err);
      json res = {{"ok", ok}, {"error", err}, {"vts", vts.GetStatusJson()}};
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    if (method == "vtsDisconnect") {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      vts.Disconnect();
      std::array<uint8_t, langrig::kParamCount> empty_mask{};
      rig.SetVtsParametersFast(langrig::ParamValues{}, empty_mask, false);
      json res = {{"ok", true}, {"vts", vts.GetStatusJson()}};
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    if (method == "vtsCalibrate") {
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      vts.Calibrate();
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "vtsSetConfig") {
      const std::string cfg_str = GetMapString(args, "configJson", "{}");
      json j = json::parse(cfg_str, nullptr, false);
      if (j.is_object()) {
        qitide::VtsTrackerConfig cfg;
        cfg.mirror = j.value("mirror", true);
        cfg.smoothing = j.value("smoothing", 0.35f);
        cfg.headSensitivity = j.value("headSensitivity", 1.15f);
        cfg.eyeSensitivity = j.value("eyeSensitivity", 1.15f);
        cfg.mouthSensitivity = j.value("mouthSensitivity", 1.15f);
        std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
        vts.SetConfig(cfg);
      }
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "renderPoseToPng") {
      const std::string params_str = GetMapString(args, "paramsJson", "{}");
      const uint32_t w = static_cast<uint32_t>(
          std::clamp(GetMapInt(args, "width", 960), 64, 4096));
      const uint32_t h = static_cast<uint32_t>(
          std::clamp(GetMapInt(args, "height", 1200), 64, 4096));
      const std::string out_path_str = GetMapString(args, "outPath");
      const std::string bg_hex = GetMapString(args, "bgHex");
      const bool transparent = GetMapBool(args, "transparent", false);

      fs::path out_path;
      if (!out_path_str.empty()) {
        out_path = fs::u8path(out_path_str);
      } else {
        std::error_code ec;
        const auto ts = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
        out_path = fs::temp_directory_path(ec) /
                   ("langrig_pose_" + std::to_string(ts) + ".png");
      }

      json pose = json::parse(params_str, nullptr, false);
      if (!pose.is_object()) pose = json::object();

      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      langrig::ViewConfig ov = view_cfg;
      ov.zoom = static_cast<float>(GetMapDouble(args, "zoom", view_cfg.zoom));
      ov.panX = static_cast<float>(GetMapDouble(args, "panX", view_cfg.panX));
      ov.panY = static_cast<float>(GetMapDouble(args, "panY", view_cfg.panY));
      ov.transparentBg = transparent;
      if (args && args->find(flutter::EncodableValue("showSkeletonOverlay")) != args->end()) {
        ov.showSkeletonOverlay = GetMapBool(args, "showSkeletonOverlay", ov.showSkeletonOverlay);
      }
      if (args && args->find(flutter::EncodableValue("showMeshWireframe")) != args->end()) {
        ov.showMeshWireframe = GetMapBool(args, "showMeshWireframe", ov.showMeshWireframe);
      }
      if (!bg_hex.empty()) {
        ParseHexColorRgb(bg_hex, ov.bgR, ov.bgG, ov.bgB);
      }

      const bool ok = rig.RenderPoseToPng(pose, w, h, out_path, &ov);
      const auto out_u8 = out_path.u8string();
      json res = {
          {"ok", ok},
          {"error", ok ? "" : "RENDER_POSE_FAILED"},
          {"path", std::string(out_u8.begin(), out_u8.end())},
          {"width", w},
          {"height", h},
      };
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    if (method == "renderSheetToPng") {
      const std::string spec_str = GetMapString(args, "specPath");
      const std::string out_str = GetMapString(args, "outPath");
      if (spec_str.empty() || out_str.empty()) {
        result->Success(flutter::EncodableValue(
            json{{"ok", false}, {"error", "MISSING_PATHS"}}.dump()));
        return;
      }
      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      std::string err;
      const bool ok =
          rig.RenderSheetToPng(fs::u8path(spec_str), fs::u8path(out_str), &err);
      json res = {{"ok", ok}, {"error", err}, {"path", out_str}};
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    if (method == "exportToMoc3") {
      const std::string out_dir_str = GetMapString(args, "outDir");
      if (out_dir_str.empty()) {
        result->Success(flutter::EncodableValue(
            json{{"ok", false}, {"error", "MISSING_OUT_DIR"}}.dump()));
        return;
      }
      langrig::Moc3ExportOptions opts;
      opts.modelId = GetMapString(args, "id");
      opts.modelName = GetMapString(args, "name");
      opts.atlasSize = static_cast<uint32_t>(
          std::clamp(GetMapInt(args, "atlasSize", 2048), 512, 4096));
      opts.includePhysics = GetMapBool(args, "includePhysics", true);
      opts.includeExpressions = GetMapBool(args, "includeExpressions", true);
      opts.includeCdi = GetMapBool(args, "includeCdi", true);
      opts.includeVtubeJson = GetMapBool(args, "includeVtubeJson", true);
      opts.includeIdleMotion = GetMapBool(args, "includeIdleMotion", true);

      std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
      json report;
      std::string err;
      const bool ok = rig.ExportToMoc3(fs::u8path(out_dir_str), opts, &report, &err);
      if (!ok) {
        result->Success(flutter::EncodableValue(
            json{{"ok", false}, {"error", err.empty() ? "EXPORT_MOC3_FAILED" : err}}.dump()));
        return;
      }
      result->Success(flutter::EncodableValue(report.dump()));
      return;
    }

    result->NotImplemented();
  }

  void Shutdown() {
    if (shutting_down.exchange(true)) return;
    StopRenderThread();

    std::lock_guard<PriorityEngineMutex> lock(engine_mutex);
    native_stage.Destroy();
    obs_window.Close();
    spout_sender.Stop();
    vts.Disconnect();
    if (texture_registrar && texture_id >= 0) {
      texture_registrar->UnregisterTexture(texture_id);
      texture_id = -1;
    }
    {
      std::lock_guard<std::mutex> slock(surface_mutex);
      shared_surface = SharedSurface{};
      stage_back_rtv.Reset();
      stage_back_texture.Reset();
    }
    rig.Shutdown();
    ReleaseGpuTimersLocked();
    cached_adapter3.Reset();
    d3d_context.Reset();
    d3d_device.Reset();
  }
};

LangRigFlutterBridge::LangRigFlutterBridge(
    HWND hwnd,
    HWND flutter_view_hwnd,
    flutter::BinaryMessenger* messenger,
    flutter::TextureRegistrar* texture_registrar,
    IDXGIAdapter* preferred_adapter)
    : impl_(std::make_unique<Impl>()) {
  impl_->hwnd = hwnd;
  impl_->flutter_view_hwnd = flutter_view_hwnd;
  impl_->texture_registrar = texture_registrar;
  impl_->preferred_adapter = preferred_adapter;
  impl_->channel =
      std::make_unique<flutter::MethodChannel<flutter::EncodableValue>>(
          messenger, "qitide/langrig",
          &flutter::StandardMethodCodec::GetInstance());
  impl_->channel->SetMethodCallHandler(
      [raw = impl_.get()](
          const flutter::MethodCall<flutter::EncodableValue>& call,
          std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>>
              result) { raw->HandleMethodCall(call, std::move(result)); });
}

LangRigFlutterBridge::~LangRigFlutterBridge() { Shutdown(); }

void LangRigFlutterBridge::FlushUiEvents() {
  if (impl_) impl_->FlushUiEvents();
}

void LangRigFlutterBridge::Shutdown() {
  if (impl_) impl_->Shutdown();
}
