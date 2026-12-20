#include "langrig_flutter_bridge.hpp"

#include <d3d11.h>
#include <dxgi.h>
#include <flutter/encodable_value.h>
#include <flutter/method_channel.h>
#include <flutter/standard_method_codec.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>

#include "langrig_engine.hpp"
#include "vts_udp_tracker.hpp"

namespace {

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
using nlohmann::json;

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

}  // namespace

struct LangRigFlutterBridge::Impl {
  HWND hwnd = nullptr;
  flutter::TextureRegistrar* texture_registrar = nullptr;
  ComPtr<IDXGIAdapter> preferred_adapter;
  std::unique_ptr<flutter::MethodChannel<flutter::EncodableValue>> channel;
  std::unique_ptr<flutter::TextureVariant> texture_variant;
  int64_t texture_id = -1;

  ComPtr<ID3D11Device> d3d_device;
  ComPtr<ID3D11DeviceContext> d3d_context;

  std::mutex surface_mutex;
  SharedSurface surfaces[2];
  int front_index = 0;
  uint32_t target_width = 768;
  uint32_t target_height = 960;

  langrig::LangRigEngine rig;
  qitide::VtsUdpTracker vts;
  langrig::ViewConfig view_cfg;

  std::chrono::steady_clock::time_point last_tick{};
  std::chrono::steady_clock::time_point fps_window_start{};
  std::chrono::steady_clock::time_point last_status_push{};
  int fps_frames = 0;
  float current_fps = 60.0f;
  bool shutting_down = false;

  bool CreateSharedSurfacesLocked(uint32_t w, uint32_t h) {
    if (!d3d_device) return false;
    w = std::clamp(w, 64u, 4096u);
    h = std::clamp(h, 64u, 4096u);

    SharedSurface next[2];
    for (int i = 0; i < 2; ++i) {
      D3D11_TEXTURE2D_DESC desc = {};
      desc.Width = w;
      desc.Height = h;
      desc.MipLevels = 1;
      desc.ArraySize = 1;
      desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      desc.SampleDesc.Count = 1;
      desc.Usage = D3D11_USAGE_DEFAULT;
      desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
      desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED;

      HRESULT hr = d3d_device->CreateTexture2D(&desc, nullptr, &next[i].texture);
      if (FAILED(hr) || !next[i].texture) return false;

      hr = d3d_device->CreateRenderTargetView(next[i].texture.Get(), nullptr,
                                              &next[i].rtv);
      if (FAILED(hr) || !next[i].rtv) return false;

      ComPtr<IDXGIResource> dxgi_res;
      hr = next[i].texture.As(&dxgi_res);
      if (FAILED(hr) || !dxgi_res) return false;
      HANDLE hShared = nullptr;
      hr = dxgi_res->GetSharedHandle(&hShared);
      if (FAILED(hr) || !hShared) return false;

      next[i].shared_handle = hShared;
      next[i].width = w;
      next[i].height = h;
    }

    surfaces[0] = std::move(next[0]);
    surfaces[1] = std::move(next[1]);
    target_width = w;
    target_height = h;
    front_index = 0;
    return true;
  }

  bool EnsureInitialized(uint32_t w, uint32_t h) {
    if (d3d_device) {
      ResizeSurfaces(w, h);
      return texture_id >= 0;
    }
    if (!CreateD3D11Device(preferred_adapter.Get(), d3d_device, d3d_context)) {
      return false;
    }
    const fs::path exe_dir = GetExecutableDirectory();
    if (!rig.Initialize(d3d_device.Get(), d3d_context.Get(), exe_dir.wstring(),
                        w, h)) {
      return false;
    }
    // Default transparent background so Valance surface shows cleanly behind
    // the character unless user chooses Studio/Dark/Chroma backdrop.
    view_cfg.transparentBg = true;
    view_cfg.zoom = 1.02f;
    rig.SetViewConfig(view_cfg);
    rig.AutoDiscoverAndLoadModel();

    {
      std::lock_guard<std::mutex> lock(surface_mutex);
      if (!CreateSharedSurfacesLocked(w, h)) return false;
    }

    texture_variant = std::make_unique<flutter::TextureVariant>(
        flutter::GpuSurfaceTexture(
            kFlutterDesktopGpuSurfaceTypeDxgiSharedHandle,
            [this](size_t /*req_w*/,
                   size_t /*req_h*/) -> const FlutterDesktopGpuSurfaceDescriptor* {
              std::lock_guard<std::mutex> lock(surface_mutex);
              if (shutting_down) return nullptr;
              const auto& s = surfaces[front_index];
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
    last_tick = std::chrono::steady_clock::now();
    fps_window_start = last_tick;
    last_status_push = last_tick;

    RenderOneFrame(1.0f / 60.0f);
    return texture_id >= 0;
  }

  void ResizeSurfaces(uint32_t w, uint32_t h) {
    w = std::clamp(w, 64u, 4096u);
    h = std::clamp(h, 64u, 4096u);
    if (w == target_width && h == target_height && surfaces[0].texture) return;
    {
      std::lock_guard<std::mutex> lock(surface_mutex);
      CreateSharedSurfacesLocked(w, h);
    }
    rig.OnResize(w, h);
    RenderOneFrame(1.0f / 60.0f);
  }

  void RenderOneFrame(float dt) {
    if (shutting_down || !d3d_device || !d3d_context || texture_id < 0) return;

    int back_idx = 0;
    ComPtr<ID3D11RenderTargetView> rtv;
    uint32_t w = 0;
    uint32_t h = 0;
    {
      std::lock_guard<std::mutex> lock(surface_mutex);
      back_idx = 1 - front_index;
      rtv = surfaces[back_idx].rtv;
      w = surfaces[back_idx].width;
      h = surfaces[back_idx].height;
    }
    if (!rtv || w == 0 || h == 0) return;

    rig.UpdateAndRender(dt, rtv.Get(), w, h);
    d3d_context->Flush();

    {
      std::lock_guard<std::mutex> lock(surface_mutex);
      front_index = back_idx;
    }
    texture_registrar->MarkTextureFrameAvailable(texture_id);
  }

  json BuildFullStatusJson() const {
    return json{
        {"engine", rig.GetStatusJson(current_fps)},
        {"vts", vts.GetStatusJson()},
        {"textureId", texture_id},
        {"surfaceWidth", target_width},
        {"surfaceHeight", target_height},
    };
  }

  void PushStatusEvent(const char* event_name = "onStatus") {
    if (!channel || shutting_down) return;
    channel->InvokeMethod(
        event_name,
        std::make_unique<flutter::EncodableValue>(BuildFullStatusJson().dump()));
  }

  void TickFrame() {
    if (shutting_down || !d3d_device || texture_id < 0) return;

    const auto now = std::chrono::steady_clock::now();
    float dt = std::chrono::duration<float>(now - last_tick).count();
    last_tick = now;
    dt = std::clamp(dt, 1.0f / 240.0f, 0.05f);

    if (rig.CheckHotReload()) {
      PushStatusEvent("onHotReload");
    }

    std::unordered_map<std::string, float> vts_params;
    int hotkey = -1;
    const bool vts_active = vts.SampleParameters(dt, vts_params, &hotkey);
    rig.SetVtsParameters(vts_params, vts_active);
    if (hotkey > 0 && channel) {
      channel->InvokeMethod("onVtsHotkey",
                            std::make_unique<flutter::EncodableValue>(hotkey));
    }

    if (!view_cfg.renderPaused) {
      RenderOneFrame(dt);
    }

    fps_frames++;
    const float fps_elapsed =
        std::chrono::duration<float>(now - fps_window_start).count();
    if (fps_elapsed >= 0.5f) {
      current_fps = static_cast<float>(fps_frames) / fps_elapsed;
      fps_frames = 0;
      fps_window_start = now;
    }

    const float push_elapsed =
        std::chrono::duration<float>(now - last_status_push).count();
    if (push_elapsed >= 0.5f) {
      last_status_push = now;
      PushStatusEvent("onStatus");
    }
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
      if (d3d_device) {
        ResizeSurfaces(w, h);
      }
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "getStatus") {
      result->Success(flutter::EncodableValue(BuildFullStatusJson().dump()));
      return;
    }

    if (method == "getRigJson") {
      result->Success(flutter::EncodableValue(rig.GetRigJson().dump()));
      return;
    }

    if (method == "loadModel") {
      const std::string path_utf8 = GetMapString(args, "path");
      std::string err;
      const bool ok =
          !path_utf8.empty() && rig.LoadModelFromFile(fs::u8path(path_utf8), &err);
      if (ok) RenderOneFrame(1.0f / 60.0f);
      json res = {{"ok", ok}, {"error", err}, {"status", BuildFullStatusJson()}};
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    if (method == "openModelDialog") {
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
          {L"LangRig Character Model (*.l2rig.json)", L"*.l2rig.json"},
          {L"All Files (*.*)", L"*.*"},
      };
      dlg->SetFileTypes(ARRAYSIZE(filters), filters);
      dlg->SetTitle(L"打开 LangRig 模型 (.l2rig.json)");
      if (SUCCEEDED(dlg->Show(hwnd))) {
        ComPtr<IShellItem> item;
        if (SUCCEEDED(dlg->GetResult(&item)) && item) {
          PWSTR file_path = nullptr;
          if (SUCCEEDED(
                  item->GetDisplayName(SIGDN_FILESYSPATH, &file_path)) &&
              file_path) {
            fs::path p(file_path);
            CoTaskMemFree(file_path);
            std::string err;
            const bool ok = rig.LoadModelFromFile(p, &err);
            if (ok) RenderOneFrame(1.0f / 60.0f);
            json res = {
                {"ok", ok},
                {"cancelled", false},
                {"error", err},
                {"status", BuildFullStatusJson()},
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

    if (method == "reloadModel") {
      std::string err;
      const bool ok = rig.ReloadCurrentModel(&err);
      if (ok) RenderOneFrame(1.0f / 60.0f);
      json res = {{"ok", ok}, {"error", err}, {"status", BuildFullStatusJson()}};
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    if (method == "saveRig") {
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
      std::string err;
      const bool ok = rig.PatchRigDotPath(dot_path, val, save, &err);
      if (ok) RenderOneFrame(1.0f / 60.0f);
      json res = {{"ok", ok}, {"error", err}, {"status", BuildFullStatusJson()}};
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    if (method == "setParams") {
      const std::string params_str = GetMapString(args, "paramsJson", "{}");
      const bool reset_others = GetMapBool(args, "resetOthers", false);
      json pj = json::parse(params_str, nullptr, false);
      if (pj.is_object()) {
        std::unordered_map<std::string, float> patch;
        patch.reserve(pj.size());
        for (auto it = pj.begin(); it != pj.end(); ++it) {
          if (it.value().is_number()) {
            patch[it.key()] = it.value().get<float>();
          }
        }
        rig.SetParametersPatch(patch, reset_others);
      }
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "setExpression") {
      rig.SetExpression(GetMapString(args, "id", "default"));
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "triggerEarTwitch") {
      rig.TriggerEarTwitch(
          GetMapString(args, "side", "both"),
          static_cast<float>(GetMapDouble(args, "strength", 1.0)));
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "triggerTailWag") {
      rig.TriggerTailWag(
          static_cast<float>(GetMapDouble(args, "strength", 1.0)));
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "setParts") {
      const std::string parts_str = GetMapString(args, "partsJson", "{}");
      json pj = json::parse(parts_str, nullptr, false);
      if (pj.is_object()) {
        std::unordered_map<std::string, std::pair<bool, float>> patch;
        for (auto it = pj.begin(); it != pj.end(); ++it) {
          if (!it.value().is_object()) continue;
          patch[it.key()] = {it.value().value("visible", true),
                             it.value().value("opacity", 1.0f)};
        }
        rig.SetPartVisibilityPatch(patch);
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
        rig.SetPhysicsConfig(pc);
      }
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "resetPhysics") {
      rig.ResetPhysics();
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "setViewConfig") {
      const std::string view_str = GetMapString(args, "viewJson", "{}");
      json j = json::parse(view_str, nullptr, false);
      if (j.is_object()) {
        view_cfg.zoom = j.value("zoom", view_cfg.zoom);
        view_cfg.panX = j.value("panX", view_cfg.panX);
        view_cfg.panY = j.value("panY", view_cfg.panY);
        view_cfg.transparentBg = j.value("transparent", view_cfg.transparentBg);
        view_cfg.showMeshWireframe =
            j.value("showMeshWireframe", view_cfg.showMeshWireframe);
        view_cfg.head9AxisEnabled =
            j.value("head9AxisEnabled", view_cfg.head9AxisEnabled);
        view_cfg.renderPaused = j.value("renderPaused", view_cfg.renderPaused);
        if (j.contains("bgHex") && j["bgHex"].is_string()) {
          ParseHexColorRgb(j["bgHex"].get<std::string>(), view_cfg.bgR,
                           view_cfg.bgG, view_cfg.bgB);
        }
        rig.SetViewConfig(view_cfg);
      }
      result->Success(flutter::EncodableValue(true));
      return;
    }

    if (method == "vtsConnect") {
      const std::string ip = GetMapString(args, "ip");
      const uint16_t port =
          static_cast<uint16_t>(std::clamp(GetMapInt(args, "port", 21412), 1, 65535));
      std::string err;
      const bool ok = vts.Connect(ip, port, &err);
      json res = {{"ok", ok}, {"error", err}, {"vts", vts.GetStatusJson()}};
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    if (method == "vtsDisconnect") {
      vts.Disconnect();
      rig.SetVtsParameters({}, false);
      json res = {{"ok", true}, {"vts", vts.GetStatusJson()}};
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    if (method == "vtsCalibrate") {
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

      langrig::ViewConfig ov = view_cfg;
      ov.zoom = static_cast<float>(GetMapDouble(args, "zoom", view_cfg.zoom));
      ov.panX = static_cast<float>(GetMapDouble(args, "panX", view_cfg.panX));
      ov.panY = static_cast<float>(GetMapDouble(args, "panY", view_cfg.panY));
      ov.transparentBg = transparent;
      if (!bg_hex.empty()) {
        ParseHexColorRgb(bg_hex, ov.bgR, ov.bgG, ov.bgB);
      }

      json pose = json::parse(params_str, nullptr, false);
      if (!pose.is_object()) pose = json::object();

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
      std::string err;
      const bool ok =
          rig.RenderSheetToPng(fs::u8path(spec_str), fs::u8path(out_str), &err);
      json res = {{"ok", ok}, {"error", err}, {"path", out_str}};
      result->Success(flutter::EncodableValue(res.dump()));
      return;
    }

    result->NotImplemented();
  }

  void Shutdown() {
    if (shutting_down) return;
    shutting_down = true;
    vts.Disconnect();
    if (texture_registrar && texture_id >= 0) {
      texture_registrar->UnregisterTexture(texture_id);
      texture_id = -1;
    }
    {
      std::lock_guard<std::mutex> lock(surface_mutex);
      surfaces[0] = SharedSurface{};
      surfaces[1] = SharedSurface{};
    }
    rig.Shutdown();
    d3d_context.Reset();
    d3d_device.Reset();
  }
};

LangRigFlutterBridge::LangRigFlutterBridge(
    HWND hwnd,
    flutter::BinaryMessenger* messenger,
    flutter::TextureRegistrar* texture_registrar,
    IDXGIAdapter* preferred_adapter)
    : impl_(std::make_unique<Impl>()) {
  impl_->hwnd = hwnd;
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

void LangRigFlutterBridge::TickFrame() {
  if (impl_) impl_->TickFrame();
}

void LangRigFlutterBridge::Shutdown() {
  if (impl_) impl_->Shutdown();
}
