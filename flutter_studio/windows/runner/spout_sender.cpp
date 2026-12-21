#include "spout_sender.hpp"

#include <dxgi.h>

#include <algorithm>
#include <climits>
#include <cstring>
#include <set>
#include <string>

namespace qitide {

namespace {

constexpr int kSpoutMaxSenders = 64;
constexpr size_t kSpoutMaxNameLen = 256;

#pragma pack(push, 1)
struct SpoutSharedTextureInfo {
  uint32_t shareHandle;
  uint32_t width;
  uint32_t height;
  uint32_t format;
  uint32_t usage;
  uint8_t description[256];
  uint32_t partnerId;
};
#pragma pack(pop)
static_assert(sizeof(SpoutSharedTextureInfo) == 280,
              "Spout2 SharedTextureInfo must be exactly 280 bytes");

void ReadSenderSetFromBuffer(const char* buffer,
                             std::set<std::string>& out_names,
                             int max_senders) {
  out_names.clear();
  if (!buffer) return;
  const char* p = buffer;
  char name[kSpoutMaxNameLen] = {};
  for (int i = 0; i < max_senders; ++i) {
    std::memcpy(name, p, kSpoutMaxNameLen);
    name[kSpoutMaxNameLen - 1] = '\0';
    if (static_cast<unsigned char>(name[0]) == 0) break;
    out_names.insert(std::string(name));
    p += kSpoutMaxNameLen;
  }
}

void WriteSenderSetToBuffer(const std::set<std::string>& names,
                            char* buffer,
                            int max_senders) {
  if (!buffer) return;
  char* p = buffer;
  int i = 0;
  for (const auto& name : names) {
    if (i >= max_senders) break;
    std::memset(p, 0, kSpoutMaxNameLen);
    strncpy_s(p, kSpoutMaxNameLen, name.c_str(), _TRUNCATE);
    p += kSpoutMaxNameLen;
    ++i;
  }
  if (i < max_senders) {
    *p = '\0';
  }
}

std::string SanitizeSenderName(const std::string& raw) {
  std::string out = raw.empty() ? "QiTide LangRig Studio" : raw;
  if (out.size() >= kSpoutMaxNameLen) {
    out.resize(kSpoutMaxNameLen - 1);
  }
  return out;
}

}  // namespace

bool Spout2Sender::SharedMem::CreateOrOpen(const std::string& name,
                                           size_t bytes) {
  Close();
  if (name.empty() || bytes == 0) return false;

  map = ::CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                             static_cast<DWORD>(bytes), name.c_str());
  if (!map) return false;

  if (::GetLastError() == ERROR_ALREADY_EXISTS) {
    ::SetLastError(NO_ERROR);
  }

  view = ::MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, 0);
  if (!view) {
    Close();
    return false;
  }

  const std::string mutex_name = name + "_mutex";
  mutex = ::CreateMutexA(nullptr, FALSE, mutex_name.c_str());
  if (!mutex) {
    Close();
    return false;
  }
  size = bytes;
  return true;
}

void* Spout2Sender::SharedMem::Lock(DWORD timeout_ms) {
  if (!mutex || !view) return nullptr;
  const DWORD res = ::WaitForSingleObject(mutex, timeout_ms);
  if (res == WAIT_OBJECT_0 || res == WAIT_ABANDONED) {
    return view;
  }
  return nullptr;
}

void Spout2Sender::SharedMem::Unlock() {
  if (mutex) {
    ::ReleaseMutex(mutex);
  }
}

void Spout2Sender::SharedMem::Close() {
  if (view) {
    ::UnmapViewOfFile(view);
    view = nullptr;
  }
  if (map) {
    ::CloseHandle(map);
    map = nullptr;
  }
  if (mutex) {
    ::CloseHandle(mutex);
    mutex = nullptr;
  }
  size = 0;
}

Spout2Sender::~Spout2Sender() { Stop(); }

bool Spout2Sender::CreateSharedTexture(ID3D11Device* device,
                                       uint32_t width,
                                       uint32_t height) {
  if (!device) return false;
  width = std::clamp(width, 64u, 4096u);
  height = std::clamp(height, 64u, 4096u);

  // 1. Shared GPU texture visible to OBS / Spout2 receivers (NEVER cleared or bound as RTV during frame!)
  D3D11_TEXTURE2D_DESC shared_desc = {};
  shared_desc.Width = width;
  shared_desc.Height = height;
  shared_desc.MipLevels = 1;
  shared_desc.ArraySize = 1;
  shared_desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  shared_desc.SampleDesc.Count = 1;
  shared_desc.Usage = D3D11_USAGE_DEFAULT;
  shared_desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
  shared_desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED;

  Microsoft::WRL::ComPtr<ID3D11Texture2D> next_shared;
  if (FAILED(device->CreateTexture2D(&shared_desc, nullptr, &next_shared)) || !next_shared) {
    return false;
  }

  // 2. Private offscreen backbuffer where scene + PostFX/shaders render completely isolated from OBS
  D3D11_TEXTURE2D_DESC back_desc = shared_desc;
  back_desc.MiscFlags = 0;

  Microsoft::WRL::ComPtr<ID3D11Texture2D> next_back;
  if (FAILED(device->CreateTexture2D(&back_desc, nullptr, &next_back)) || !next_back) {
    return false;
  }

  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> next_back_rtv;
  if (FAILED(device->CreateRenderTargetView(next_back.Get(), nullptr, &next_back_rtv)) ||
      !next_back_rtv) {
    return false;
  }

  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> next_back_srv;
  if (FAILED(device->CreateShaderResourceView(next_back.Get(), nullptr, &next_back_srv)) ||
      !next_back_srv) {
    return false;
  }

  Microsoft::WRL::ComPtr<ID3D11Query> next_fence;
  D3D11_QUERY_DESC qd = {};
  qd.Query = D3D11_QUERY_EVENT;
  device->CreateQuery(&qd, &next_fence);

  Microsoft::WRL::ComPtr<IDXGIResource> dxgi_res;
  if (FAILED(next_shared.As(&dxgi_res)) || !dxgi_res) return false;

  HANDLE h_shared = nullptr;
  if (FAILED(dxgi_res->GetSharedHandle(&h_shared)) || !h_shared) return false;

  texture_ = std::move(next_shared);
  back_texture_ = std::move(next_back);
  back_rtv_ = std::move(next_back_rtv);
  back_srv_ = std::move(next_back_srv);
  publish_fence_ = std::move(next_fence);
  shared_handle_ = h_shared;
  width_ = width;
  height_ = height;
  return true;
}

bool Spout2Sender::WriteSenderInfo() {
  void* ptr = sender_info_mem_.Lock();
  if (!ptr) return false;

  SpoutSharedTextureInfo info = {};
  info.shareHandle = PtrToUint(shared_handle_);
  info.width = width_;
  info.height = height_;
  info.format = static_cast<uint32_t>(DXGI_FORMAT_B8G8R8A8_UNORM);
  info.usage = 0;
  info.partnerId = 0;  // GPU DirectX shared texture mode

  char exe_path[256] = {};
  ::GetModuleFileNameA(nullptr, exe_path, sizeof(exe_path) - 1);
  std::memcpy(info.description, exe_path, sizeof(info.description));

  std::memcpy(ptr, &info, sizeof(info));
  sender_info_mem_.Unlock();
  return true;
}

bool Spout2Sender::RegisterInSenderList() {
  if (!sender_names_mem_.CreateOrOpen("SpoutSenderNames",
                                      kSpoutMaxSenders * kSpoutMaxNameLen)) {
    return false;
  }
  if (!active_sender_mem_.CreateOrOpen("ActiveSenderName", kSpoutMaxNameLen)) {
    return false;
  }

  if (auto* buf = static_cast<char*>(sender_names_mem_.Lock())) {
    std::set<std::string> names;
    ReadSenderSetFromBuffer(buf, names, kSpoutMaxSenders);
    names.insert(sender_name_);
    WriteSenderSetToBuffer(names, buf, kSpoutMaxSenders);
    sender_names_mem_.Unlock();
  } else {
    return false;
  }

  if (auto* active_buf = static_cast<char*>(active_sender_mem_.Lock())) {
    std::memset(active_buf, 0, kSpoutMaxNameLen);
    strncpy_s(active_buf, kSpoutMaxNameLen, sender_name_.c_str(), _TRUNCATE);
    active_sender_mem_.Unlock();
  }
  return true;
}

void Spout2Sender::UnregisterFromSenderList() {
  if (sender_name_.empty()) return;

  if (auto* buf = static_cast<char*>(sender_names_mem_.Lock())) {
    std::set<std::string> names;
    ReadSenderSetFromBuffer(buf, names, kSpoutMaxSenders);
    names.erase(sender_name_);
    WriteSenderSetToBuffer(names, buf, kSpoutMaxSenders);

    if (auto* active_buf = static_cast<char*>(active_sender_mem_.Lock())) {
      char current_active[kSpoutMaxNameLen] = {};
      std::memcpy(current_active, active_buf, kSpoutMaxNameLen);
      current_active[kSpoutMaxNameLen - 1] = '\0';
      if (sender_name_ == current_active || names.size() <= 1) {
        std::memset(active_buf, 0, kSpoutMaxNameLen);
        if (!names.empty()) {
          strncpy_s(active_buf, kSpoutMaxNameLen, names.begin()->c_str(),
                    _TRUNCATE);
        }
      }
      active_sender_mem_.Unlock();
    }
    sender_names_mem_.Unlock();
  }
}

bool Spout2Sender::Start(ID3D11Device* device,
                         const std::string& sender_name,
                         uint32_t width,
                         uint32_t height) {
  const std::string clean_name = SanitizeSenderName(sender_name);
  if (active_ && sender_name_ == clean_name) {
    return EnsureSize(device, width, height);
  }
  Stop();

  if (!CreateSharedTexture(device, width, height)) {
    Stop();
    return false;
  }

  sender_name_ = clean_name;
  if (!sender_info_mem_.CreateOrOpen(sender_name_,
                                     sizeof(SpoutSharedTextureInfo))) {
    Stop();
    return false;
  }

  const std::string access_mutex_name = sender_name_ + "_SpoutAccessMutex";
  access_mutex_ = ::CreateMutexA(nullptr, FALSE, access_mutex_name.c_str());

  const std::string sem_name = sender_name_ + "_Count_Semaphore";
  count_semaphore_ =
      ::CreateSemaphoreA(nullptr, 1, LONG_MAX, sem_name.c_str());

  if (!WriteSenderInfo() || !RegisterInSenderList()) {
    Stop();
    return false;
  }

  active_ = true;
  return true;
}

bool Spout2Sender::EnsureSize(ID3D11Device* device,
                              uint32_t width,
                              uint32_t height) {
  if (!active_) return false;
  width = std::clamp(width, 64u, 4096u);
  height = std::clamp(height, 64u, 4096u);
  if (width == width_ && height == height_ && texture_ && back_texture_ && back_rtv_) {
    return true;
  }
  const bool locked = LockAccess(50);
  const bool ok = CreateSharedTexture(device, width, height) && WriteSenderInfo();
  if (locked && access_mutex_) {
    ::ReleaseMutex(access_mutex_);
  }
  return ok;
}

bool Spout2Sender::LockAccess(DWORD timeout_ms) {
  if (!active_) return false;
  if (!access_mutex_) return true;
  const DWORD res = ::WaitForSingleObject(access_mutex_, timeout_ms);
  return (res == WAIT_OBJECT_0 || res == WAIT_ABANDONED);
}

bool Spout2Sender::PublishBackBuffer(ID3D11DeviceContext* context,
                                     DWORD lock_timeout_ms) {
  if (!active_ || !context || !texture_ || !back_texture_) return false;
  if (!LockAccess(lock_timeout_ms)) return false;

  context->CopyResource(texture_.Get(), back_texture_.Get());
  if (publish_fence_) {
    context->End(publish_fence_.Get());
  }
  context->Flush();

  // Wait for GPU to commit the CopyResource into shared VRAM before releasing SpoutAccessMutex
  // so OBS (running on a separate D3D11 device) NEVER observes a half-drawn or cleared frame!
  if (publish_fence_) {
    BOOL done = FALSE;
    const ULONGLONG t0 = ::GetTickCount64();
    int polls = 0;
    while (context->GetData(publish_fence_.Get(), &done, sizeof(done), 0) == S_FALSE) {
      if (::GetTickCount64() - t0 >= 12) break;
      if (++polls < 8) {
        ::SwitchToThread();
      } else {
        ::Sleep(1);
      }
    }
  }

  if (access_mutex_) {
    ::ReleaseMutex(access_mutex_);
  }
  if (count_semaphore_) {
    ::ReleaseSemaphore(count_semaphore_, 1, nullptr);
  }
  return true;
}

void Spout2Sender::UnlockAndSignal(ID3D11DeviceContext* context) {
  if (context) {
    context->Flush();
  }
  if (access_mutex_) {
    ::ReleaseMutex(access_mutex_);
  }
  if (count_semaphore_) {
    ::ReleaseSemaphore(count_semaphore_, 1, nullptr);
  }
}

void Spout2Sender::Stop() {
  if (active_) {
    UnregisterFromSenderList();
  }
  active_ = false;
  if (access_mutex_) {
    ::CloseHandle(access_mutex_);
    access_mutex_ = nullptr;
  }
  if (count_semaphore_) {
    ::CloseHandle(count_semaphore_);
    count_semaphore_ = nullptr;
  }
  sender_info_mem_.Close();
  active_sender_mem_.Close();
  sender_names_mem_.Close();
  publish_fence_.Reset();
  back_srv_.Reset();
  back_rtv_.Reset();
  back_texture_.Reset();
  texture_.Reset();
  shared_handle_ = nullptr;
  sender_name_.clear();
  width_ = 0;
  height_ = 0;
}

}  // namespace qitide
