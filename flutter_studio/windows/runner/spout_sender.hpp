#ifndef RUNNER_SPOUT_SENDER_H_
#define RUNNER_SPOUT_SENDER_H_

#include <d3d11.h>
#include <windows.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>

namespace qitide {

// Zero-dependency native Windows Spout2 DirectX 11 GPU texture sender.
// Binary-compatible with leadedge/Spout2 2.007+ and OBS Spout2 Capture plugin:
//   - "SpoutSenderNames" / "ActiveSenderName" / "<senderName>" shared memory maps
//   - 280-byte SharedTextureInfo with DXGI_FORMAT_B8G8R8A8_UNORM shared handle
//   - "<senderName>_SpoutAccessMutex" + "<senderName>_Count_Semaphore" frame sync
class Spout2Sender {
 public:
  Spout2Sender() = default;
  ~Spout2Sender();

  Spout2Sender(const Spout2Sender&) = delete;
  Spout2Sender& operator=(const Spout2Sender&) = delete;

  bool Start(ID3D11Device* device,
             const std::string& sender_name,
             uint32_t width,
             uint32_t height);
  bool EnsureSize(ID3D11Device* device, uint32_t width, uint32_t height);
  void Stop();

  bool IsActive() const { return active_; }
  const std::string& SenderName() const { return sender_name_; }
  uint32_t Width() const { return width_; }
  uint32_t Height() const { return height_; }
  HANDLE SharedHandle() const { return shared_handle_; }

  ID3D11Texture2D* Texture() const { return texture_.Get(); }
  ID3D11Texture2D* BackTexture() const { return back_texture_.Get(); }
  ID3D11RenderTargetView* BackRtv() const { return back_rtv_.Get(); }
  ID3D11ShaderResourceView* BackSrv() const { return back_srv_.Get(); }
  ID3D11RenderTargetView* Rtv() const { return back_rtv_.Get(); }
  ID3D11ShaderResourceView* Srv() const { return back_srv_.Get(); }

  // Atomically publish the completed private backbuffer into the shared Spout2 texture:
  // acquires SpoutAccessMutex ONLY for the CopyResource + GPU event fence so OBS NEVER reads
  // a cleared/partial frame (eliminates black-frame flicker when PostFX / custom shaders are active!).
  bool PublishBackBuffer(ID3D11DeviceContext* context, DWORD lock_timeout_ms = 16);

  // Acquire the Spout2 per-sender texture access mutex before rendering/copying.
  bool LockAccess(DWORD timeout_ms = 16);
  // Flush D3D11 commands, release the access mutex, and signal frame semaphore.
  void UnlockAndSignal(ID3D11DeviceContext* context);

 private:
  struct SharedMem {
    HANDLE map = nullptr;
    HANDLE mutex = nullptr;
    void* view = nullptr;
    size_t size = 0;

    bool CreateOrOpen(const std::string& name, size_t bytes);
    void* Lock(DWORD timeout_ms = 67);
    void Unlock();
    void Close();
  };

  bool CreateSharedTexture(ID3D11Device* device, uint32_t width, uint32_t height);
  bool WriteSenderInfo();
  bool RegisterInSenderList();
  void UnregisterFromSenderList();

  bool active_ = false;
  std::string sender_name_;
  uint32_t width_ = 0;
  uint32_t height_ = 0;

  Microsoft::WRL::ComPtr<ID3D11Texture2D> texture_;
  Microsoft::WRL::ComPtr<ID3D11Texture2D> back_texture_;
  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> back_rtv_;
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> back_srv_;
  Microsoft::WRL::ComPtr<ID3D11Query> publish_fence_;
  HANDLE shared_handle_ = nullptr;

  SharedMem sender_names_mem_;
  SharedMem active_sender_mem_;
  SharedMem sender_info_mem_;
  HANDLE access_mutex_ = nullptr;
  HANDLE count_semaphore_ = nullptr;
};

}  // namespace qitide

#endif  // RUNNER_SPOUT_SENDER_H_
