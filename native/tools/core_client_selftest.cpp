#include <windows.h>

#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "../core_daemon/core_ipc_wire.hpp"
#include "../rhi/rhi_device.hpp"
#include "../src/d3d11_texture_loader.hpp"

namespace {

using json = nlohmann::json;
namespace fs = std::filesystem;

bool RpcCall(HANDLE pipe, int& nextId, const std::string& method, const json& params, json& outResult) {
  json req = {{"jsonrpc", "2.0"}, {"id", nextId++}, {"method", method}, {"params", params}};
  const std::string s = req.dump();
  if (!langrig::ipc::SendFrame(pipe, langrig::ipc::kChannelJsonRpc, s.data(), s.size())) return false;

  langrig::ipc::FrameHeader hdr;
  std::vector<uint8_t> payload;
  if (!langrig::ipc::RecvFrame(pipe, hdr, payload)) return false;
  if (hdr.channel != langrig::ipc::kChannelJsonRpc) return false;
  json resp = json::parse(payload.begin(), payload.end(), nullptr, false);
  if (resp.is_discarded() || !resp.contains("result")) return false;
  outResult = resp["result"];
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 4) {
    std::cerr << "Usage: core_client_selftest <langrig-core.exe> <model.l2rig> <out_frame.png>\n";
    return 1;
  }
  const std::string coreExe = argv[1];
  const std::string modelPath = argv[2];
  const std::string outPngPath = argv[3];
  const std::string instanceId = "selftest_" + std::to_string(::GetCurrentProcessId());
  const std::string pipeName = "\\\\.\\pipe\\langrig-core-" + instanceId;

  // 1. Spawn langrig-core.exe as a completely independent OS process
  std::string cmdLine = "\"" + coreExe + "\" --instance " + instanceId;
  STARTUPINFOA si = {};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi = {};
  std::vector<char> cmdBuf(cmdLine.begin(), cmdLine.end());
  cmdBuf.push_back('\0');
  if (!::CreateProcessA(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
    std::cerr << "[FAIL] Failed to spawn langrig-core.exe (err=" << ::GetLastError() << ")\n";
    return 2;
  }

  HANDLE pipe = INVALID_HANDLE_VALUE;
  for (int i = 0; i < 60; ++i) {
    pipe = ::CreateFileA(pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (pipe != INVALID_HANDLE_VALUE) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  if (pipe == INVALID_HANDLE_VALUE) {
    std::cerr << "[FAIL] Timed out connecting to Named Pipe " << pipeName << "\n";
    ::TerminateProcess(pi.hProcess, 1);
    return 3;
  }

  int rpcId = 1;
  json res;

  // 2. Handshake (core.hello)
  if (!RpcCall(pipe, rpcId, "core.hello", json::object(), res) || !res.value("ok", false)) {
    std::cerr << "[FAIL] core.hello failed: " << res.dump() << "\n";
    ::TerminateProcess(pi.hProcess, 1);
    return 4;
  }
  std::cout << "[OK] Connected to standalone langrig-core.exe (pid=" << res.value("pid", 0)
            << ", rhi=" << res.value("rhiBackend", "") << ", gpu=" << res.value("gpuName", "") << ")\n";

  // 3. Load .l2rig single-file ZIP model inside separate langrig-core.exe process
  if (!RpcCall(pipe, rpcId, "scene.load", {{"path", modelPath}}, res) || !res.value("ok", false)) {
    std::cerr << "[FAIL] scene.load failed: " << res.dump() << "\n";
    ::TerminateProcess(pi.hProcess, 1);
    return 5;
  }
  std::cout << "[OK] Loaded .l2rig model in standalone daemon\n";

  // 4. Send high-frequency Binary ParamFrame (channel 0x02, zero JSON)
  std::unordered_map<std::string, float> pose = {
      {"ParamAngleX", -22.0f},
      {"ParamAngleZ", -16.0f},
      {"ParamMouthOpenY", 0.80f},
      {"ParamEyeLOpen", 0.0f},
      {"ParamEyeROpen", 1.0f},
  };
  auto binFrame = langrig::ipc::EncodeParamFrame(123456, true, pose);
  if (!langrig::ipc::SendFrame(pipe, langrig::ipc::kChannelParamFrame, binFrame.data(), binFrame.size())) {
    std::cerr << "[FAIL] Failed to send binary ParamFrame\n";
    ::TerminateProcess(pi.hProcess, 1);
    return 6;
  }

  // Set zoom/framing & test live in-memory scene.applyDelta
  RpcCall(pipe, rpcId, "render.setView", {{"zoom", 1.65f}, {"panY", -0.22f}, {"head9Axis", true}}, res);
  RpcCall(pipe, rpcId, "scene.applyDelta", {{"revision", 1}, {"ops", json::array()}}, res);

  // 5. Request Cross-Process DXGI Shared NT Handle duplicated into OUR client PID!
  if (!RpcCall(pipe, rpcId, "render.setSurface",
               {{"surfaceId", "selftest_shell"},
                {"width", 640},
                {"height", 800},
                {"clientPid", static_cast<uint32_t>(::GetCurrentProcessId())}},
               res) ||
      !res.value("ok", false)) {
    std::cerr << "[FAIL] render.setSurface failed: " << res.dump() << "\n";
    ::TerminateProcess(pi.hProcess, 1);
    return 7;
  }

  const auto& surf = res["surface"];
  langrig::rhi::SharedSurfaceDesc desc;
  desc.surfaceId = surf.value("surfaceId", "");
  desc.width = surf.value("width", 0u);
  desc.height = surf.value("height", 0u);
  desc.format = langrig::rhi::PixelFormat::BGRA8_UNORM;
  desc.backend = langrig::rhi::BackendKind::D3D11;
  desc.handleType = langrig::rhi::SharedHandleType::DxgiNtHandle;
  desc.handleValue = surf.value("handleValue", static_cast<uint64_t>(0));
  desc.generation = surf.value("generation", static_cast<uint64_t>(0));

  // Wait briefly for one animated frame publish, then open the duplicated cross-process NT handle on OUR RHI device
  std::this_thread::sleep_for(std::chrono::milliseconds(150));

  std::string err;
  auto shellRhi = langrig::rhi::CreateDefaultRhiDevice(langrig::rhi::BackendKind::D3D11, false, &err);
  if (!shellRhi) {
    std::cerr << "[FAIL] Client shell RHI init failed: " << err << "\n";
    ::TerminateProcess(pi.hProcess, 1);
    return 8;
  }
  auto openedTex = shellRhi->OpenSharedTexture(desc, &err);
  if (!openedTex) {
    std::cerr << "[FAIL] Cross-process OpenSharedTexture failed: " << err << "\n";
    ::TerminateProcess(pi.hProcess, 1);
    return 9;
  }

  if (!openedTex->AcquireSync(1, 2000)) {
    std::cerr << "[FAIL] Cross-process AcquireSync(1) timed out\n";
    ::TerminateProcess(pi.hProcess, 1);
    return 10;
  }
  std::vector<uint8_t> bgra;
  const bool readOk = shellRhi->ReadbackTexture(*openedTex, bgra);
  openedTex->ReleaseSync(0);
  ::CloseHandle(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(desc.handleValue)));

  if (!readOk || bgra.size() != desc.width * desc.height * 4) {
    std::cerr << "[FAIL] Cross-process ReadbackTexture failed\n";
    ::TerminateProcess(pi.hProcess, 1);
    return 11;
  }

  // Verify non-blank live rendered character pixels exist across the frame
  size_t nonBgPixels = 0;
  for (size_t i = 0; i < bgra.size(); i += 4) {
    if (std::abs(int(bgra[i + 0]) - 248) > 12 || std::abs(int(bgra[i + 1]) - 245) > 12 ||
        std::abs(int(bgra[i + 2]) - 243) > 12) {
      nonBgPixels++;
    }
  }
  if (nonBgPixels < 20000) {
    std::cerr << "[FAIL] Cross-process frame appears blank (nonBgPixels=" << nonBgPixels << ")\n";
    ::TerminateProcess(pi.hProcess, 1);
    return 12;
  }

  fs::create_directories(fs::path(outPngPath).parent_path());
  ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  if (!qitide::SavePixelBufferToPngWic(
          bgra.data(), desc.width, desc.height, desc.width * 4, /*isBgra=*/true, /*unpremultiply=*/false, fs::path(outPngPath))) {
    std::cerr << "[FAIL] SavePixelBufferToPngWic failed\n";
    ::TerminateProcess(pi.hProcess, 1);
    return 13;
  }
  ::CoUninitialize();
  std::cout << "[OK] Captured ZERO-COPY cross-process frame from langrig-core.exe -> " << outPngPath
            << " (" << nonBgPixels << " character pixels!)\n";

  // 6. Query metrics and gracefully shut down standalone daemon
  RpcCall(pipe, rpcId, "core.metrics", json::object(), res);
  std::cout << "[OK] Daemon metrics: publishedFrames=" << res.value("publishedFrames", 0)
            << " activeClients=" << res.value("activeClients", 0) << "\n";
  RpcCall(pipe, rpcId, "core.shutdown", {{"force", true}}, res);
  ::CloseHandle(pipe);

  ::WaitForSingleObject(pi.hProcess, 5000);
  ::CloseHandle(pi.hThread);
  ::CloseHandle(pi.hProcess);
  std::cout << "[OK] Standalone langrig-core.exe exited cleanly.\n";
  return 0;
}
