#include <windows.h>
#include <timeapi.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "../rhi/rhi_device.hpp"
#include "../src/langrig_engine.hpp"
#include "../src/vts_udp_tracker.hpp"
#include "core_ipc_wire.hpp"
#include "spout_sender.hpp"

namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;

struct CoreDaemonState {
  std::string instanceId = "default";
  std::string pipeName;
  fs::path lockfilePath;
  std::wstring exeDir;

  std::unique_ptr<langrig::rhi::IRhiDevice> rhi;
  langrig::LangRigEngine engine;
  qitide::VtsUdpTracker vts;
  qitide::Spout2Sender spout;

  std::mutex engineMu;
  langrig::ViewConfig stageView;
  langrig::ViewConfig spoutView;
  int targetFps = 60;
  bool spoutEnabled = false;
  std::string spoutName = "QiTideLangRigCore";
  uint32_t spoutW = 1080;
  uint32_t spoutH = 1080;

  // Cross-process zero-copy shared preview surface (DXGI Shared NT Handle + KeyedMutex)
  std::unique_ptr<langrig::rhi::IRhiTexture> sharedPreviewTex;
  uint32_t previewW = 0;
  uint32_t previewH = 0;
  uint64_t previewGeneration = 0;
  std::atomic<bool> previewHasClient{false};
  std::atomic<uint64_t> publishedFrames{0};
  std::atomic<uint64_t> skippedPreviewFrames{0};
  std::atomic<float> currentFps{0.0f};
  std::atomic<int> activeClients{0};
  std::atomic<bool> running{true};
};

fs::path ResolveLockfilePath(const std::string& instanceId) {
  const char* localApp = std::getenv("LOCALAPPDATA");
  fs::path base = (localApp && *localApp) ? fs::path(localApp) : fs::temp_directory_path();
  fs::path dir = base / L"QiTideLangRigStudio";
  std::error_code ec;
  fs::create_directories(dir, ec);
  std::string clean;
  for (char c : instanceId) {
    if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_') clean.push_back(c);
  }
  if (clean.empty()) clean = "default";
  return dir / ("core-" + clean + ".json");
}

std::string FormatHexHandle(uint64_t h) {
  std::ostringstream oss;
  oss << "0x" << std::hex << std::uppercase << std::setw(16) << std::setfill('0') << h;
  return oss.str();
}

void WriteDiscoveryLockfile(const CoreDaemonState& st) {
  const auto nowEpoch =
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::system_clock::now().time_since_epoch())
          .count();
  json j = {
      {"pid", static_cast<uint64_t>(::GetCurrentProcessId())},
      {"instanceId", st.instanceId},
      {"protocol", "langrig-core-ipc/1.0"},
      {"endpoint", st.pipeName},
      {"rhiBackend", st.rhi ? langrig::rhi::BackendKindToString(st.rhi->Backend()) : "none"},
      {"gpuName", st.rhi ? st.rhi->AdapterName() : ""},
      {"startedAtMs", nowEpoch},
  };
  const fs::path tmpPath = st.lockfilePath.wstring() + L".tmp";
  {
    std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
    const std::string s = j.dump(2) + "\n";
    ofs.write(s.data(), static_cast<std::streamsize>(s.size()));
  }
  std::error_code ec;
  fs::rename(tmpPath, st.lockfilePath, ec);
  if (ec) {
    std::ofstream ofs(st.lockfilePath, std::ios::binary | std::ios::trunc);
    const std::string s = j.dump(2) + "\n";
    ofs.write(s.data(), static_cast<std::streamsize>(s.size()));
  }
}

json HandleRpcLocked(CoreDaemonState& st, const std::string& method, const json& params) {
  if (method == "core.hello") {
    return {
        {"ok", true},
        {"coreVersion", "2.0.0-alpha"},
        {"protocol", "langrig-core-ipc/1.0"},
        {"pid", static_cast<uint64_t>(::GetCurrentProcessId())},
        {"rhiBackend", langrig::rhi::BackendKindToString(st.rhi->Backend())},
        {"gpuName", st.rhi->AdapterName()},
        {"sharedSurfaceMode", "dxgi_nt_handle"},
        {"capabilities",
         json::array({"langrig_v2_zip", "rig_graph_v2", "rhi_d3d11", "dxgi_nt_shared_surface", "spout2", "vts_udp",
                      "binary_param_frame"})},
    };
  }

  if (method == "core.metrics") {
    const auto vram = st.rhi->QueryVramStats();
    json j = st.engine.GetStatusJson(st.currentFps.load());
    j["ok"] = true;
    j["publishedFrames"] = st.publishedFrames.load();
    j["skippedPreviewFrames"] = st.skippedPreviewFrames.load();
    j["activeClients"] = st.activeClients.load();
    j["spoutActive"] = st.spout.IsActive();
    j["rhiVram"] = {
        {"adapterName", vram.adapterName},
        {"localUsageMB", vram.localUsageMB},
        {"localBudgetMB", vram.localBudgetMB},
        {"sharedUsageMB", vram.sharedUsageMB},
    };
    return j;
  }

  if (method == "core.shutdown") {
    const bool force = params.value("force", false);
    if (!force && st.spout.IsActive() && st.activeClients.load() > 1) {
      return {{"ok", false}, {"error", "CORE_BUSY_ACTIVE_BROADCAST_OR_CLIENTS"}};
    }
    st.running.store(false);
    return {{"ok", true}, {"shuttingDown", true}};
  }

  if (method == "scene.load") {
    const std::string rawPath = params.value("path", "");
    if (rawPath.empty()) return {{"ok", false}, {"error", "MISSING_PATH"}};
    std::string err;
    const bool ok = st.engine.LoadModelFromFile(fs::u8path(rawPath), &err);
    if (!ok) return {{"ok", false}, {"error", err.empty() ? "SCENE_LOAD_FAILED" : err}};
    // Render one immediate frame so shared surfaces see the newly loaded character immediately
    st.engine.StepAndDeform(0.0f);
    json status = st.engine.GetStatusJson(st.currentFps.load());
    status["ok"] = true;
    return status;
  }

  if (method == "scene.reload") {
    const std::string scope = params.value("scope", "all");
    std::string err;
    const bool ok = (scope == "artwork") ? st.engine.RebuildPartsCache(&err)
                                         : st.engine.ReloadCurrentModel(&err);
    return {{"ok", ok}, {"error", err}};
  }

  if (method == "scene.applyDelta") {
    const int64_t rev = params.value("revision", 0);
    if (!params.contains("ops") || !params["ops"].is_array()) {
      return {{"ok", false}, {"error", "MISSING_OPS_ARRAY"}};
    }
    std::unordered_map<std::string, langrig::PartPatch> partPatches;
    for (const auto& op : params["ops"]) {
      if (!op.is_object()) continue;
      const std::string kind = op.value("op", "");
      if (kind == "node.patch") {
        const std::string nodeId = op.value("nodeId", "");
        if (nodeId.empty() || !op.contains("patch") || !op["patch"].is_object()) continue;
        const auto& p = op["patch"];
        langrig::PartPatch pp;
        if (p.contains("visible") && p["visible"].is_boolean()) pp.visible = p["visible"].get<bool>();
        if (p.contains("opacity") && p["opacity"].is_number()) pp.opacity = p["opacity"].get<float>();
        if (p.contains("blendMode") && p["blendMode"].is_string()) {
          pp.blendMode = langrig::LayerBlendModeFromString(p["blendMode"].get<std::string>());
        }
        partPatches[nodeId] = pp;
      } else if (kind == "skeleton.patch" && op.contains("patch") && op["patch"].is_object()) {
        st.engine.PatchSkeletonJson(op["patch"], nullptr);
      }
    }
    if (!partPatches.empty()) {
      st.engine.SetPartPatch(partPatches);
    }
    st.engine.MarkVisualDirty();
    return {{"ok", true}, {"appliedRevision", rev}, {"patchedNodes", partPatches.size()}};
  }

  if (method == "scene.setExpression") {
    const std::string id = params.value("id", "default");
    if (params.value("toggle", false)) st.engine.ToggleExpression(id);
    else st.engine.SetExpression(id);
    return {{"ok", true}, {"id", id}};
  }

  if (method == "scene.controlMotion") {
    std::string err;
    const bool ok = st.engine.ControlMotionJson(params, &err);
    return {{"ok", ok}, {"motion", st.engine.GetMotionStatusJson()}, {"error", err}};
  }

  if (method == "scene.impulse") {
    const std::string type = params.value("type", "");
    const float strength = params.value("strength", 1.0f);
    if (type == "ear_twitch") st.engine.TriggerEarTwitch(params.value("side", "both"), strength);
    else if (type == "tail_wag") st.engine.TriggerTailWag(strength);
    else if (type == "physics_reset") st.engine.ResetPhysics();
    else return {{"ok", false}, {"error", "UNKNOWN_IMPULSE_TYPE"}};
    return {{"ok", true}, {"type", type}};
  }

  if (method == "render.setSurface") {
    const std::string surfaceId = params.value("surfaceId", "studio_main");
    const uint32_t w = std::clamp<uint32_t>(params.value("width", 1280u), 64u, 4096u);
    const uint32_t h = std::clamp<uint32_t>(params.value("height", 720u), 64u, 4096u);
    const uint32_t clientPid = params.value("clientPid", 0u);
    if (params.contains("targetFps") && params["targetFps"].is_number_integer()) {
      st.targetFps = std::clamp(params["targetFps"].get<int>(), 0, 240);
    }

    if (!st.sharedPreviewTex || st.previewW != w || st.previewH != h) {
      std::string err;
      auto nextTex = st.rhi->CreateSharedRenderTarget(
          w, h, langrig::rhi::PixelFormat::BGRA8_UNORM, /*useKeyedMutex=*/true, &err);
      if (!nextTex) {
        return {{"ok", false}, {"error", err.empty() ? "SHARED_SURFACE_ALLOC_FAILED" : err}};
      }
      st.sharedPreviewTex = std::move(nextTex);
      st.previewW = w;
      st.previewH = h;
      st.previewGeneration++;
      st.engine.OnResize(w, h);
    }

    auto desc = st.sharedPreviewTex->GetSharedDesc(surfaceId, st.previewGeneration);
    uint64_t exportedHandle = desc.handleValue;

    // Duplicate the NT handle directly into the requesting Thin Shell process if clientPid != self
    if (clientPid != 0 && clientPid != ::GetCurrentProcessId()) {
      HANDLE hTargetProc = ::OpenProcess(PROCESS_DUP_HANDLE, FALSE, clientPid);
      if (!hTargetProc) {
        return {{"ok", false}, {"error", "OPEN_CLIENT_PROCESS_FAILED"}};
      }
      HANDLE dupHandle = nullptr;
      const BOOL dupOk = ::DuplicateHandle(
          ::GetCurrentProcess(),
          reinterpret_cast<HANDLE>(static_cast<uintptr_t>(desc.handleValue)),
          hTargetProc,
          &dupHandle,
          0,
          FALSE,
          DUPLICATE_SAME_ACCESS);
      ::CloseHandle(hTargetProc);
      if (!dupOk || !dupHandle) {
        return {{"ok", false}, {"error", "DUPLICATE_NT_HANDLE_FAILED"}};
      }
      exportedHandle = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(dupHandle));
    }

    st.previewHasClient.store(true);
    // Immediately render a fresh frame into the shared surface so the client sees live pixels on frame 0
    if (st.engine.IsModelLoaded() && st.sharedPreviewTex->AcquireSync(0, 50)) {
      st.engine.StepAndDeform(0.0f);
      auto* rtv = static_cast<ID3D11RenderTargetView*>(st.sharedPreviewTex->NativeRtvPtr());
      st.engine.RenderStage(st.stageView, rtv, st.previewW, st.previewH);
      st.rhi->Flush();
      st.sharedPreviewTex->ReleaseSync(1);
      st.publishedFrames.fetch_add(1);
    }

    return {
        {"ok", true},
        {"surface",
         {
             {"surfaceId", desc.surfaceId},
             {"width", desc.width},
             {"height", desc.height},
             {"pixelFormat", langrig::rhi::PixelFormatToString(desc.format)},
             {"backend", langrig::rhi::BackendKindToString(desc.backend)},
             {"handleType", langrig::rhi::SharedHandleTypeToString(desc.handleType)},
             {"handleValue", exportedHandle},
             {"handleHex", FormatHexHandle(exportedHandle)},
             {"syncMode", desc.syncMode},
             {"generation", desc.generation},
         }},
    };
  }

  if (method == "render.setView") {
    if (params.contains("zoom") && params["zoom"].is_number()) st.stageView.zoom = params["zoom"].get<float>();
    if (params.contains("panX") && params["panX"].is_number()) st.stageView.panX = params["panX"].get<float>();
    if (params.contains("panY") && params["panY"].is_number()) st.stageView.panY = params["panY"].get<float>();
    if (params.contains("wireframe") && params["wireframe"].is_boolean()) {
      st.stageView.showMeshWireframe = params["wireframe"].get<bool>();
    }
    if (params.contains("skeletonOverlay") && params["skeletonOverlay"].is_boolean()) {
      st.stageView.showSkeletonOverlay = params["skeletonOverlay"].get<bool>();
    }
    if (params.contains("head9Axis") && params["head9Axis"].is_boolean()) {
      st.stageView.head9AxisEnabled = params["head9Axis"].get<bool>();
    }
    if (params.contains("transparentBg") && params["transparentBg"].is_boolean()) {
      st.stageView.transparentBg = params["transparentBg"].get<bool>();
    }
    if (params.contains("paused") && params["paused"].is_boolean()) {
      st.stageView.renderPaused = params["paused"].get<bool>();
    }
    st.engine.SetViewConfig(st.stageView);
    return {{"ok", true}};
  }

  if (method == "render.setPostFx") {
    std::string err;
    const bool ok = st.engine.PatchPostFxJson(params, &err);
    return {{"ok", ok}, {"postFx", st.engine.GetPostFxStatusJson()}, {"error", err}};
  }

  if (method == "render.capturePng") {
    const uint32_t w = std::clamp<uint32_t>(params.value("width", 640u), 64u, 2560u);
    const uint32_t h = std::clamp<uint32_t>(params.value("height", 800u), 64u, 2560u);
    const std::string outPath = params.value("outPath", "");
    if (outPath.empty()) return {{"ok", false}, {"error", "MISSING_OUT_PATH"}};
    langrig::ViewConfig vc = st.stageView;
    if (params.contains("zoom") && params["zoom"].is_number()) vc.zoom = params["zoom"].get<float>();
    if (params.contains("panX") && params["panX"].is_number()) vc.panX = params["panX"].get<float>();
    if (params.contains("panY") && params["panY"].is_number()) vc.panY = params["panY"].get<float>();
    if (params.contains("transparent") && params["transparent"].is_boolean()) {
      vc.transparentBg = params["transparent"].get<bool>();
    }
    const json pPatch = (params.contains("params") && params["params"].is_object()) ? params["params"] : json::object();
    const bool ok = st.engine.RenderPoseToPng(pPatch, w, h, fs::u8path(outPath), &vc);
    return {{"ok", ok}, {"path", outPath}};
  }

  if (method == "output.configure") {
    if (params.contains("spoutName") && params["spoutName"].is_string()) {
      st.spoutName = params["spoutName"].get<std::string>();
    }
    if (params.contains("width") && params["width"].is_number_unsigned()) {
      st.spoutW = std::clamp<uint32_t>(params["width"].get<uint32_t>(), 64u, 3840u);
    }
    if (params.contains("height") && params["height"].is_number_unsigned()) {
      st.spoutH = std::clamp<uint32_t>(params["height"].get<uint32_t>(), 64u, 2160u);
    }
    if (params.contains("spoutEnabled") && params["spoutEnabled"].is_boolean()) {
      st.spoutEnabled = params["spoutEnabled"].get<bool>();
    }
    auto* d3dDev = static_cast<ID3D11Device*>(st.rhi->NativeDevicePtr());
    if (st.spoutEnabled) {
      if (!st.spout.IsActive()) st.spout.Start(d3dDev, st.spoutName, st.spoutW, st.spoutH);
      else st.spout.EnsureSize(d3dDev, st.spoutW, st.spoutH);
    } else if (st.spout.IsActive()) {
      st.spout.Stop();
    }
    st.spoutView = st.stageView;
    st.spoutView.transparentBg = true;
    return {
        {"ok", true},
        {"outputState",
         {
             {"spoutActive", st.spout.IsActive()},
             {"spoutName", st.spout.SenderName()},
             {"width", st.spoutW},
             {"height", st.spoutH},
         }},
    };
  }

  if (method == "tracking.configure") {
    const std::string action = params.value("action", "");
    if (action == "connect") {
      std::string err;
      const bool ok = st.vts.Connect(params.value("host", ""), params.value("port", 21412), &err);
      return {{"ok", ok}, {"error", err}};
    }
    if (action == "disconnect") {
      st.vts.Disconnect();
      return {{"ok", true}};
    }
    return {{"ok", true}};
  }

  if (method == "tracking.calibrate") {
    st.vts.Calibrate();
    return {{"ok", true}};
  }

  return {{"ok", false}, {"error", "METHOD_NOT_FOUND:" + method}};
}

void HandleClientPipe(CoreDaemonState* st, HANDLE hPipe) {
  st->activeClients.fetch_add(1);
  langrig::ipc::FrameHeader hdr;
  std::vector<uint8_t> payload;

  while (st->running.load() && langrig::ipc::RecvFrame(hPipe, hdr, payload)) {
    if (hdr.channel == langrig::ipc::kChannelJsonRpc) {
      json req = json::parse(payload.begin(), payload.end(), nullptr, false);
      json resp;
      if (req.is_discarded() || !req.is_object()) {
        resp = {{"jsonrpc", "2.0"}, {"id", nullptr}, {"error", {{"code", -32700}, {"message", "PARSE_ERROR"}}}};
      } else {
        const json id = req.contains("id") ? req["id"] : json(nullptr);
        const std::string method = req.value("method", "");
        const json params = (req.contains("params") && req["params"].is_object()) ? req["params"] : json::object();
        json result;
        {
          std::lock_guard<std::mutex> lock(st->engineMu);
          result = HandleRpcLocked(*st, method, params);
        }
        resp = {{"jsonrpc", "2.0"}, {"id", id}, {"result", result}};
      }
      const std::string outStr = resp.dump();
      if (!langrig::ipc::SendFrame(hPipe, langrig::ipc::kChannelJsonRpc, outStr.data(), outStr.size())) {
        break;
      }
    } else if (hdr.channel == langrig::ipc::kChannelParamFrame) {
      uint64_t ts = 0;
      bool resetOthers = false;
      std::unordered_map<std::string, float> params;
      if (langrig::ipc::DecodeParamFrame(payload.data(), payload.size(), ts, resetOthers, params)) {
        std::lock_guard<std::mutex> lock(st->engineMu);
        st->engine.SetParametersPatch(params, resetOthers);
      }
    }
  }

  ::FlushFileBuffers(hPipe);
  ::DisconnectNamedPipe(hPipe);
  ::CloseHandle(hPipe);
  st->activeClients.fetch_sub(1);
}

void PipeAcceptLoop(CoreDaemonState* st) {
  while (st->running.load()) {
    HANDLE hPipe = ::CreateNamedPipeA(
        st->pipeName.c_str(),
        PIPE_ACCESS_DUPLEX,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
        PIPE_UNLIMITED_INSTANCES,
        65536,
        65536,
        0,
        nullptr);
    if (hPipe == INVALID_HANDLE_VALUE) {
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
      continue;
    }
    const BOOL connected = ::ConnectNamedPipe(hPipe, nullptr)
                               ? TRUE
                               : (::GetLastError() == ERROR_PIPE_CONNECTED);
    if (!connected || !st->running.load()) {
      ::CloseHandle(hPipe);
      continue;
    }
    std::thread(HandleClientPipe, st, hPipe).detach();
  }
}

}  // namespace

int main(int argc, char** argv) {
  ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  ::timeBeginPeriod(1);

  CoreDaemonState st;
  std::string initialModel;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--instance" && i + 1 < argc) st.instanceId = argv[++i];
    else if (a == "--model" && i + 1 < argc) initialModel = argv[++i];
  }

  wchar_t exePathBuf[MAX_PATH] = {};
  ::GetModuleFileNameW(nullptr, exePathBuf, MAX_PATH);
  st.exeDir = fs::path(exePathBuf).parent_path().wstring();
  st.pipeName = "\\\\.\\pipe\\langrig-core-" + st.instanceId;
  st.lockfilePath = ResolveLockfilePath(st.instanceId);

  std::string err;
  st.rhi = langrig::rhi::CreateDefaultRhiDevice(langrig::rhi::BackendKind::D3D11, false, &err);
  if (!st.rhi) {
    std::cerr << "[langrig-core] RHI init failed: " << err << "\n";
    ::timeEndPeriod(1);
    return 1;
  }

  st.stageView.bgR = 0.953f;
  st.stageView.bgG = 0.961f;
  st.stageView.bgB = 0.973f;
  if (!st.engine.InitializeWithRhi(st.rhi.get(), st.exeDir, 1280, 720)) {
    std::cerr << "[langrig-core] Engine init failed\n";
    ::timeEndPeriod(1);
    return 2;
  }
  st.engine.SetViewConfig(st.stageView);

  if (!initialModel.empty()) {
    st.engine.LoadModelFromFile(fs::u8path(initialModel), &err);
  }

  WriteDiscoveryLockfile(st);
  std::thread acceptThread(PipeAcceptLoop, &st);

  // Main real-time render loop (runs independently of UI windows for rock-solid background Spout2 broadcast)
  auto prevTick = std::chrono::steady_clock::now();
  auto fpsStart = prevTick;
  int fpsFrames = 0;

  while (st.running.load()) {
    const auto now = std::chrono::steady_clock::now();
    const float dt = std::chrono::duration<float>(now - prevTick).count();
    prevTick = now;

    int capFps = 60;
    {
      std::lock_guard<std::mutex> lock(st.engineMu);
      capFps = st.targetFps;

      // Feed live VTS UDP face tracking directly into Core (zero UI hop!)
      if (st.vts.IsConnected()) {
        langrig::ParamValues vtsVals;
        std::array<uint8_t, langrig::kParamCount> vtsMask{};
        if (st.vts.SampleParametersFast(dt, vtsVals, vtsMask)) {
          st.engine.SetVtsParametersFast(vtsVals, vtsMask, true);
        }
      }

      const bool hasWork = st.engine.IsModelLoaded() && (st.previewHasClient.load() || st.spout.IsActive());
      if (hasWork) {
        st.engine.StepAndDeform(dt);

        // 1. Background Spout2 Broadcast (NEVER blocked by minimized/slow UI Shell!)
        auto* d3dCtx = static_cast<ID3D11DeviceContext*>(st.rhi->NativeContextPtr());
        if (st.spout.IsActive() && st.spout.BeginFrame(d3dCtx)) {
          st.engine.RenderCleanFeed(st.spoutView, st.spout.ActiveBackRtv(), st.spoutW, st.spoutH);
          st.spout.EndFrame(d3dCtx, false);
        }

        // 2. Non-blocking cross-process shared preview publish (max 2ms wait so Core never stalls!)
        if (st.sharedPreviewTex && st.previewHasClient.load()) {
          if (st.sharedPreviewTex->AcquireSync(0, 2)) {
            auto* rtv = static_cast<ID3D11RenderTargetView*>(st.sharedPreviewTex->NativeRtvPtr());
            st.engine.RenderStage(st.stageView, rtv, st.previewW, st.previewH);
            st.rhi->Flush();
            st.sharedPreviewTex->ReleaseSync(1);
            st.publishedFrames.fetch_add(1);
          } else {
            st.skippedPreviewFrames.fetch_add(1);
          }
        }
      }
    }

    fpsFrames++;
    const float fpsSpan = std::chrono::duration<float>(now - fpsStart).count();
    if (fpsSpan >= 0.5f) {
      st.currentFps.store(static_cast<float>(fpsFrames) / fpsSpan);
      fpsFrames = 0;
      fpsStart = now;
    }

    const int sleepMs = (capFps > 0) ? std::max(1, 1000 / capFps) : 1;
    std::this_thread::sleep_for(std::chrono::milliseconds(sleepMs));
  }

  // Wake PipeAcceptLoop by connecting once to our own pipe
  HANDLE hWake = ::CreateFileA(st.pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
  if (hWake != INVALID_HANDLE_VALUE) ::CloseHandle(hWake);
  if (acceptThread.joinable()) acceptThread.join();

  st.spout.Stop();
  st.vts.Disconnect();
  st.sharedPreviewTex.reset();
  st.engine.Shutdown();
  st.rhi.reset();

  std::error_code ec;
  fs::remove(st.lockfilePath, ec);
  ::timeEndPeriod(1);
  return 0;
}
