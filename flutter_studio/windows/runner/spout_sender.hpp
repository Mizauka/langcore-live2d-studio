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
  ID3D11Texture2D* ActiveBackTexture() const {
    return (active_write_slot_ >= 0 && active_write_slot_ < kBackSlots)
               ? back_[active_write_slot_].texture.Get()
               : nullptr;
  }
  ID3D11RenderTargetView* ActiveBackRtv() const {
    return (active_write_slot_ >= 0 && active_write_slot_ < kBackSlots)
               ? back_[active_write_slot_].rtv.Get()
               : nullptr;
  }
  ID3D11ShaderResourceView* ActiveBackSrv() const {
    return (active_write_slot_ >= 0 && active_write_slot_ < kBackSlots)
               ? back_[active_write_slot_].srv.Get()
               : nullptr;
  }

  // Non-blocking ping-pong double-buffered Spout2 pipeline (ZERO GPU-wait stalls, SINGLE Flush/frame!):
  // 1. HasUnpublishedSlot(): true if any backbuffer still awaits atomic publish to the shared OBS texture.
  // 2. TryPublishReadySlot(): non-blocking check if a previously rendered private backbuffer finished on GPU;
  //    if ready, holds SpoutAccessMutex for <0.03ms to execute one atomic CopyResource + Flush!
  // 3. BeginFrame(): polls fences non-blockingly (ZERO CopyResource, ZERO Flush!) and acquires a free slot.
  // 4. EndFrame(caller_will_flush): records GPU completion fence, publishes any completed prior slot in ONE
  //    batched Flush (combining current frame's render + prior slot's publish), and omits redundant Flush
  //    when caller_will_flush (e.g. DirectComposition Present) is about to submit the queue anyway!
  bool HasUnpublishedSlot() const;
  bool TryPublishReadySlot(ID3D11DeviceContext* context, DWORD lock_timeout_ms = 2);
  bool BeginFrame(ID3D11DeviceContext* context);
  void EndFrame(ID3D11DeviceContext* context, bool caller_will_flush = false);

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

  static constexpr int kBackSlots = 2;
  struct BackSlot {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    Microsoft::WRL::ComPtr<ID3D11Query> fence;
    bool in_flight = false;
    bool published = true;
    uint64_t seq = 0;
  };

  Microsoft::WRL::ComPtr<ID3D11Texture2D> texture_;
  BackSlot back_[kBackSlots];
  int next_write_slot_ = 0;
  int active_write_slot_ = -1;
  uint64_t frame_seq_ = 0;
  HANDLE shared_handle_ = nullptr;

  SharedMem sender_names_mem_;
  SharedMem active_sender_mem_;
  SharedMem sender_info_mem_;
  HANDLE access_mutex_ = nullptr;
  HANDLE count_semaphore_ = nullptr;
};

}  // namespace qitide

#endif  // RUNNER_SPOUT_SENDER_H_
