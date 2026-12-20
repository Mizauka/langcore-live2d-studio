#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwmapi.h>
#include <dxgi1_3.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "langrig_engine.hpp"
#include "vts_udp_tracker.hpp"
#include "webview_overlay.hpp"

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

namespace {

std::string WideToUtf8(const std::wstring& w) {
  if (w.empty()) return {};
  int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  if (len <= 0) return {};
  std::string out(static_cast<size_t>(len), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
  return out;
}

bool ParseHexColorRgb(const std::string& hex, float& r, float& g, float& b) {
  if (hex.size() == 7 && hex[0] == '#') {
    unsigned int val = 0;
    if (sscanf_s(hex.c_str() + 1, "%06x", &val) == 1) {
      r = static_cast<float>((val >> 16) & 0xFF) / 255.0f;
      g = static_cast<float>((val >> 8) & 0xFF) / 255.0f;
      b = static_cast<float>(val & 0xFF) / 255.0f;
      return true;
    }
  }
  return false;
}

bool CreateD3D11DeviceOnly(ComPtr<ID3D11Device>& outDevice, ComPtr<ID3D11DeviceContext>& outContext) {
  UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
  D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
  D3D_FEATURE_LEVEL createdLevel = D3D_FEATURE_LEVEL_11_0;
  HRESULT hr = D3D11CreateDevice(
      nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, ARRAYSIZE(levels),
      D3D11_SDK_VERSION, &outDevice, &createdLevel, &outContext);
  if (FAILED(hr)) {
    hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels, ARRAYSIZE(levels),
        D3D11_SDK_VERSION, &outDevice, &createdLevel, &outContext);
  }
  return SUCCEEDED(hr) && outDevice && outContext;
}

struct CliOptions {
  fs::path initialModelArg;
  fs::path uiDistDir;
  std::wstring devUrlOverride;
  bool headlessSmokeTest = false;
  bool renderPoseMode = false;
  std::string renderPoseJson;
  fs::path renderPoseFile;
  bool renderSheetMode = false;
  fs::path renderSheetSpec;
  fs::path outPngPath;
  uint32_t outWidth = 996;
  uint32_t outHeight = 1328;
  float zoom = 1.0f;
  float panX = 0.0f;
  float panY = 0.0f;
  std::string bgHex;
  bool transparentBg = false;
};

struct AppContext {
  HWND hwnd = nullptr;
  uint32_t width = 1360;
  uint32_t height = 860;
  bool running = true;

  fs::path exeDir;
  fs::path uiDistDir;
  fs::path initialModelArg;
  std::wstring devUrlOverride;

  ComPtr<ID3D11Device> d3dDevice;
  ComPtr<ID3D11DeviceContext> d3dContext;
  ComPtr<IDXGISwapChain1> swapChain;
  ComPtr<ID3D11RenderTargetView> backbufferRtv;

  ComPtr<IDCompositionDevice> dcompDevice;
  ComPtr<IDCompositionTarget> dcompTarget;
  ComPtr<IDCompositionVisual> rootVisual;
  ComPtr<IDCompositionVisual> rigVisual;
  ComPtr<IDCompositionVisual> uiVisual;

  langrig::LangRigEngine rig;
  qitide::VtsUdpTracker vts;
  qitide::WebViewOverlay webview;
  langrig::ViewConfig viewCfg;

  float currentFps = 60.0f;

  bool CreateD3D11AndComposition() {
    if (!CreateD3D11DeviceOnly(d3dDevice, d3dContext)) return false;

    ComPtr<IDXGIDevice> dxgiDevice;
    if (FAILED(d3dDevice.As(&dxgiDevice))) return false;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(dxgiDevice->GetAdapter(&adapter))) return false;
    ComPtr<IDXGIFactory2> factory2;
    if (FAILED(adapter->GetParent(IID_PPV_ARGS(&factory2)))) return false;

    DXGI_SWAP_CHAIN_DESC1 scDesc = {};
    scDesc.Width = std::max(1u, width);
    scDesc.Height = std::max(1u, height);
    scDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    scDesc.Stereo = FALSE;
    scDesc.SampleDesc.Count = 1;
    scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.BufferCount = 2;
    scDesc.Scaling = DXGI_SCALING_STRETCH;
    scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    scDesc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;

    HRESULT hr = factory2->CreateSwapChainForComposition(d3dDevice.Get(), &scDesc, nullptr, &swapChain);
    if (FAILED(hr) || !swapChain) return false;
    if (!RecreateRenderTargetView()) return false;

    hr = DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&dcompDevice));
    if (FAILED(hr) || !dcompDevice) return false;
    hr = dcompDevice->CreateTargetForHwnd(hwnd, TRUE, &dcompTarget);
    if (FAILED(hr) || !dcompTarget) return false;

    dcompDevice->CreateVisual(&rootVisual);
    dcompDevice->CreateVisual(&rigVisual);
    dcompDevice->CreateVisual(&uiVisual);

    rigVisual->SetContent(swapChain.Get());
    // Layer order: Bottom = Pure C++20 Direct3D 11 LangRig SwapChain; Top = Transparent WebView2 React UI
    rootVisual->AddVisual(rigVisual.Get(), FALSE, nullptr);
    rootVisual->AddVisual(uiVisual.Get(), TRUE, rigVisual.Get());

    dcompTarget->SetRoot(rootVisual.Get());
    dcompDevice->Commit();
    return true;
  }

  bool RecreateRenderTargetView() {
    backbufferRtv.Reset();
    ComPtr<ID3D11Texture2D> backBuffer;
    HRESULT hr = swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
    if (FAILED(hr) || !backBuffer) return false;
    hr = d3dDevice->CreateRenderTargetView(backBuffer.Get(), nullptr, &backbufferRtv);
    return SUCCEEDED(hr) && backbufferRtv;
  }

  void ResizeSwapChain(uint32_t newW, uint32_t newH) {
    if (newW == 0 || newH == 0 || !swapChain) return;
    if (newW == width && newH == height) return;
    width = newW;
    height = newH;
    backbufferRtv.Reset();
    d3dContext->OMSetRenderTargets(0, nullptr, nullptr);
    if (SUCCEEDED(swapChain->ResizeBuffers(2, width, height, DXGI_FORMAT_B8G8R8A8_UNORM, 0))) {
      RecreateRenderTargetView();
    }
    rig.OnResize(width, height);
    webview.Resize(static_cast<int>(width), static_cast<int>(height));
    if (dcompDevice) dcompDevice->Commit();
  }

  void PushNativeStatusToUi() {
    if (!webview.IsReady()) return;
    nlohmann::json msg = {
        {"type", "native:status"},
        {"cubism", rig.GetStatusJson(currentFps)},
        {"vts", vts.GetStatusJson()},
    };
    webview.PostJsonMessage(msg.dump());
  }

  void OpenModelDialog() {
    ComPtr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg) {
      return;
    }
    COMDLG_FILTERSPEC filters[] = {
        {L"LangRig Character Model (*.l2rig.json)", L"*.l2rig.json"},
        {L"All Files (*.*)", L"*.*"},
    };
    dlg->SetFileTypes(ARRAYSIZE(filters), filters);
    dlg->SetTitle(L"选择 LangRig 模型 (.l2rig.json)");
    if (SUCCEEDED(dlg->Show(hwnd))) {
      ComPtr<IShellItem> item;
      if (SUCCEEDED(dlg->GetResult(&item)) && item) {
        PWSTR filePath = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &filePath)) && filePath) {
          fs::path p(filePath);
          CoTaskMemFree(filePath);
          std::string err;
          bool ok = rig.LoadModelFromFile(p, &err);
          PushNativeStatusToUi();
          if (webview.IsReady()) {
            nlohmann::json res = {
                {"type", "native:model-load-result"},
                {"ok", ok},
                {"error", err},
                {"cubism", rig.GetStatusJson(currentFps)},
            };
            webview.PostJsonMessage(res.dump());
          }
        }
      }
    }
  }

  void HandleUiBridgeMessage(const std::string& rawJson) {
    nlohmann::json j = nlohmann::json::parse(rawJson, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return;
    const std::string type = j.value("type", "");

    if (type == "ui:ready" || type == "native:query-status") {
      PushNativeStatusToUi();
      return;
    }

    if (type == "params:frame" || type == "params:patch") {
      if (j.contains("params") && j["params"].is_object()) {
        std::unordered_map<std::string, float> patch;
        const auto& p = j["params"];
        patch.reserve(p.size());
        for (auto it = p.begin(); it != p.end(); ++it) {
          if (it.value().is_number()) patch[it.key()] = it.value().get<float>();
        }
        rig.SetParametersPatch(patch, type == "params:frame");
      }
      return;
    }

    if (type == "expression:set") {
      rig.SetExpression(j.value("id", "default"));
      return;
    }

    if (type == "ear:twitch") {
      rig.TriggerEarTwitch(j.value("side", "both"), j.value("strength", 1.0f));
      return;
    }

    if (type == "tail:wag") {
      rig.TriggerTailWag(j.value("strength", 1.0f));
      return;
    }

    if (type == "parts:update") {
      if (j.contains("parts") && j["parts"].is_object()) {
        std::unordered_map<std::string, std::pair<bool, float>> patch;
        for (auto it = j["parts"].begin(); it != j["parts"].end(); ++it) {
          if (!it.value().is_object()) continue;
          patch[it.key()] = {it.value().value("visible", true), it.value().value("opacity", 1.0f)};
        }
        rig.SetPartVisibilityPatch(patch);
      }
      return;
    }

    if (type == "physics:config") {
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
      return;
    }

    if (type == "physics:reset") {
      rig.ResetPhysics();
      return;
    }

    if (type == "view:update") {
      viewCfg.zoom = j.value("zoom", viewCfg.zoom);
      viewCfg.panX = j.value("panX", viewCfg.panX);
      viewCfg.panY = j.value("panY", viewCfg.panY);
      const std::string bgStyle = j.value("backgroundStyle", "studio");
      viewCfg.transparentBg = (bgStyle == "transparent") || j.value("transparent", false);
      viewCfg.showMeshWireframe = j.value("showMeshWireframe", viewCfg.showMeshWireframe);
      viewCfg.head9AxisEnabled = j.value("head9AxisEnabled", viewCfg.head9AxisEnabled);
      viewCfg.renderPaused = j.value("renderPaused", false);
      if (j.contains("bgHex") && j["bgHex"].is_string()) {
        ParseHexColorRgb(j["bgHex"].get<std::string>(), viewCfg.bgR, viewCfg.bgG, viewCfg.bgB);
      } else if (j.value("darkTheme", false)) {
        viewCfg.bgR = 0.055f;
        viewCfg.bgG = 0.075f;
        viewCfg.bgB = 0.122f;
      } else {
        viewCfg.bgR = 0.957f;
        viewCfg.bgG = 0.965f;
        viewCfg.bgB = 0.984f;
      }
      rig.SetViewConfig(viewCfg);
      return;
    }

    if (type == "model:open-dialog") {
      OpenModelDialog();
      return;
    }

    if (type == "model:load-path") {
      const std::string pathUtf8 = j.value("path", "");
      if (!pathUtf8.empty()) {
        std::string err;
        bool ok = rig.LoadModelFromFile(fs::u8path(pathUtf8), &err);
        nlohmann::json res = {
            {"type", "native:model-load-result"},
            {"ok", ok},
            {"error", err},
            {"cubism", rig.GetStatusJson(currentFps)},
        };
        webview.PostJsonMessage(res.dump());
      }
      return;
    }

    // Agent-native LangRig inspection & live patching over WebView2 bridge
    if (type == "rig:get") {
      nlohmann::json res = {
          {"type", "rig:data"},
          {"reqId", j.value("reqId", 0)},
          {"rig", rig.GetRigJson()},
      };
      webview.PostJsonMessage(res.dump());
      return;
    }

    if (type == "rig:patch") {
      std::string err;
      const bool ok = rig.PatchRigDotPath(
          j.value("path", ""),
          j.contains("value") ? j["value"] : nlohmann::json(nullptr),
          j.value("save", false),
          &err);
      nlohmann::json res = {
          {"type", "rig:patch-result"},
          {"reqId", j.value("reqId", 0)},
          {"ok", ok},
          {"error", err},
          {"cubism", rig.GetStatusJson(currentFps)},
      };
      webview.PostJsonMessage(res.dump());
      return;
    }

    if (type == "rig:reload") {
      std::string err;
      const bool ok = rig.ReloadCurrentModel(&err);
      PushNativeStatusToUi();
      nlohmann::json res = {
          {"type", "rig:reload-result"},
          {"reqId", j.value("reqId", 0)},
          {"ok", ok},
          {"error", err},
      };
      webview.PostJsonMessage(res.dump());
      return;
    }

    if (type == "rig:save") {
      std::string err;
      const bool ok = rig.SaveRigToDisk(&err);
      nlohmann::json res = {
          {"type", "rig:save-result"},
          {"reqId", j.value("reqId", 0)},
          {"ok", ok},
          {"error", err},
      };
      webview.PostJsonMessage(res.dump());
      return;
    }

    if (type == "vts:connect") {
      const std::string ip = j.value("ip", "");
      const uint16_t port = static_cast<uint16_t>(j.value("port", 21412));
      std::string err;
      const bool ok = vts.Connect(ip, port, &err);
      nlohmann::json res = {
          {"type", "vts:status"},
          {"reqId", j.value("reqId", 0)},
          {"ok", ok},
          {"error", err.empty() ? nlohmann::json(nullptr) : nlohmann::json(err)},
          {"status", vts.GetStatusJson()},
      };
      webview.PostJsonMessage(res.dump());
      return;
    }

    if (type == "vts:disconnect") {
      vts.Disconnect();
      rig.SetVtsParameters({}, false);
      nlohmann::json res = {
          {"type", "vts:status"},
          {"reqId", j.value("reqId", 0)},
          {"ok", true},
          {"status", vts.GetStatusJson()},
      };
      webview.PostJsonMessage(res.dump());
      return;
    }

    if (type == "vts:calibrate") {
      vts.Calibrate();
      return;
    }

    if (type == "vts:config") {
      qitide::VtsTrackerConfig tc;
      tc.mirror = j.value("mirror", true);
      tc.smoothing = j.value("smoothing", 0.35f);
      tc.headSensitivity = j.value("headSensitivity", 1.15f);
      tc.eyeSensitivity = j.value("eyeSensitivity", 1.15f);
      tc.mouthSensitivity = j.value("mouthSensitivity", 1.15f);
      vts.SetConfig(tc);
      return;
    }
  }
};

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  auto* app = reinterpret_cast<AppContext*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (msg == WM_NCCREATE) {
    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
    app = static_cast<AppContext*>(cs->lpCreateParams);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    return DefWindowProcW(hwnd, msg, wParam, lParam);
  }

  if (app) {
    LRESULT handledRes = 0;
    if (app->webview.HandleWindowMessage(msg, wParam, lParam, &handledRes)) {
      return handledRes;
    }

    switch (msg) {
      case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) {
          app->ResizeSwapChain(LOWORD(lParam), HIWORD(lParam));
        }
        return 0;
      case WM_KEYDOWN:
        if (wParam == 'O' && (GetKeyState(VK_CONTROL) & 0x8000)) {
          app->OpenModelDialog();
          return 0;
        }
        break;
      case WM_DESTROY:
        app->running = false;
        PostQuitMessage(0);
        return 0;
    }
  }

  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

fs::path ResolveUiDistDirectory(const fs::path& exeDir) {
  const fs::path candidates[] = {
      exeDir / "ui",
      exeDir / "dist",
      exeDir.parent_path() / "ui",
      exeDir.parent_path().parent_path() / "dist",
      exeDir.parent_path().parent_path().parent_path() / "dist",
  };
  std::error_code ec;
  for (const auto& c : candidates) {
    if (fs::is_regular_file(c / "index.html", ec)) {
      return fs::weakly_canonical(c);
    }
  }
  return exeDir / "ui";
}

CliOptions ParseCommandLine() {
  CliOptions opt;
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (!argv) return opt;

  auto nextVal = [&](int& i, const std::wstring& arg, const std::wstring& keyEq, const std::wstring& keyFlag) -> std::optional<std::wstring> {
    if (arg.rfind(keyEq, 0) == 0) return arg.substr(keyEq.size());
    if (arg == keyFlag && i + 1 < argc) return std::wstring(argv[++i]);
    return std::nullopt;
  };

  for (int i = 1; i < argc; ++i) {
    std::wstring arg(argv[i]);
    if (auto v = nextVal(i, arg, L"--url=", L"--url")) opt.devUrlOverride = *v;
    else if (auto v = nextVal(i, arg, L"--model=", L"--model")) opt.initialModelArg = fs::path(*v);
    else if (auto v = nextVal(i, arg, L"--ui=", L"--ui")) opt.uiDistDir = fs::path(*v);
    else if (auto v = nextVal(i, arg, L"--render-pose=", L"--render-pose")) {
      opt.renderPoseMode = true;
      opt.renderPoseJson = WideToUtf8(*v);
    } else if (auto v = nextVal(i, arg, L"--render-pose-file=", L"--render-pose-file")) {
      opt.renderPoseMode = true;
      opt.renderPoseFile = fs::path(*v);
    } else if (auto v = nextVal(i, arg, L"--render-sheet=", L"--render-sheet")) {
      opt.renderSheetMode = true;
      opt.renderSheetSpec = fs::path(*v);
    } else if (auto v = nextVal(i, arg, L"--out=", L"--out")) opt.outPngPath = fs::path(*v);
    else if (auto v = nextVal(i, arg, L"--width=", L"--width")) opt.outWidth = static_cast<uint32_t>(std::stoul(*v));
    else if (auto v = nextVal(i, arg, L"--height=", L"--height")) opt.outHeight = static_cast<uint32_t>(std::stoul(*v));
    else if (auto v = nextVal(i, arg, L"--zoom=", L"--zoom")) opt.zoom = std::stof(*v);
    else if (auto v = nextVal(i, arg, L"--pan-x=", L"--pan-x")) opt.panX = std::stof(*v);
    else if (auto v = nextVal(i, arg, L"--pan-y=", L"--pan-y")) opt.panY = std::stof(*v);
    else if (auto v = nextVal(i, arg, L"--bg=", L"--bg")) opt.bgHex = WideToUtf8(*v);
    else if (arg == L"--transparent") opt.transparentBg = true;
    else if (arg == L"--smoke-test") opt.headlessSmokeTest = true;
  }

  LocalFree(argv);
  return opt;
}

int RunHeadlessCli(const CliOptions& opt, const fs::path& exeDir) {
  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> context;
  if (!CreateD3D11DeviceOnly(device, context)) return 10;

  langrig::LangRigEngine engine;
  if (!engine.Initialize(device.Get(), context.Get(), exeDir.wstring(), opt.outWidth, opt.outHeight)) {
    return 11;
  }
  if (!engine.AutoDiscoverAndLoadModel(opt.initialModelArg)) {
    return 12;
  }

  langrig::ViewConfig view;
  view.zoom = opt.zoom;
  view.panX = opt.panX;
  view.panY = opt.panY;
  view.transparentBg = opt.transparentBg;
  if (!opt.bgHex.empty()) {
    ParseHexColorRgb(opt.bgHex, view.bgR, view.bgG, view.bgB);
  }

  if (opt.renderSheetMode) {
    if (opt.outPngPath.empty()) return 13;
    std::string err;
    const bool ok = engine.RenderSheetToPng(opt.renderSheetSpec, opt.outPngPath, &err);
    engine.Shutdown();
    return ok ? 0 : 14;
  }

  if (opt.renderPoseMode) {
    if (opt.outPngPath.empty()) return 15;
    nlohmann::json poseJson = nlohmann::json::object();
    if (!opt.renderPoseFile.empty()) {
      std::ifstream ifs(opt.renderPoseFile, std::ios::binary);
      if (ifs) poseJson = nlohmann::json::parse(ifs, nullptr, false);
    } else if (!opt.renderPoseJson.empty()) {
      poseJson = nlohmann::json::parse(opt.renderPoseJson, nullptr, false);
    }
    if (poseJson.is_discarded() || !poseJson.is_object()) poseJson = nlohmann::json::object();
    const bool ok = engine.RenderPoseToPng(poseJson, opt.outWidth, opt.outHeight, opt.outPngPath, &view);
    engine.Shutdown();
    return ok ? 0 : 16;
  }

  // Headless --smoke-test: render a neutral D3D11 offscreen frame and write smoke-report.json
  std::vector<uint8_t> rgba;
  const bool ok = engine.RenderPoseToRgba(nlohmann::json::object(), 512, 680, rgba, &view);
  qitide::VtsUdpTracker vts;
  nlohmann::json report = {
      {"cubism", engine.GetStatusJson(60.0f)},
      {"vts", vts.GetStatusJson()},
      {"renderOk", ok && !rgba.empty()},
  };
  const std::string dump = report.dump(2) + "\n";
  std::ofstream ofs(exeDir / L"smoke-report.json", std::ios::binary);
  if (ofs) ofs.write(dump.data(), static_cast<std::streamsize>(dump.size()));
  engine.Shutdown();
  return ok ? 0 : 17;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  wchar_t exePathBuf[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, exePathBuf, MAX_PATH);
  const fs::path exeDir = fs::path(exePathBuf).parent_path();

  const CliOptions cli = ParseCommandLine();
  if (cli.headlessSmokeTest || cli.renderPoseMode || cli.renderSheetMode) {
    const int code = RunHeadlessCli(cli, exeDir);
    CoUninitialize();
    return code;
  }

  AppContext app;
  app.exeDir = exeDir;
  app.initialModelArg = cli.initialModelArg;
  app.devUrlOverride = cli.devUrlOverride;
  app.uiDistDir = cli.uiDistDir.empty() ? ResolveUiDistDirectory(exeDir) : cli.uiDistDir;

  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
  wc.lpfnWndProc = &MainWndProc;
  wc.hInstance = hInstance;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = L"QiTideNativeStudioWndClass";
  RegisterClassExW(&wc);

  RECT wr = {0, 0, static_cast<LONG>(app.width), static_cast<LONG>(app.height)};
  AdjustWindowRectEx(&wr, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_NOREDIRECTIONBITMAP);

  app.hwnd = CreateWindowExW(
      WS_EX_NOREDIRECTIONBITMAP,
      wc.lpszClassName,
      L"亓月 QiTide Studio — LangRig Native (C++20 / Direct3D 11)",
      WS_OVERLAPPEDWINDOW,
      CW_USEDEFAULT,
      CW_USEDEFAULT,
      wr.right - wr.left,
      wr.bottom - wr.top,
      nullptr,
      nullptr,
      hInstance,
      &app);
  if (!app.hwnd) {
    CoUninitialize();
    return 1;
  }

  RECT clientRc = {};
  GetClientRect(app.hwnd, &clientRc);
  app.width = static_cast<uint32_t>(std::max<LONG>(1, clientRc.right - clientRc.left));
  app.height = static_cast<uint32_t>(std::max<LONG>(1, clientRc.bottom - clientRc.top));

  if (!app.CreateD3D11AndComposition()) {
    MessageBoxW(app.hwnd, L"无法初始化 Direct3D 11 / DirectComposition 渲染管线。", L"QiTide Native Studio", MB_ICONERROR);
    DestroyWindow(app.hwnd);
    CoUninitialize();
    return 2;
  }

  app.rig.Initialize(app.d3dDevice.Get(), app.d3dContext.Get(), app.exeDir.wstring(), app.width, app.height);
  app.rig.AutoDiscoverAndLoadModel(app.initialModelArg);

  app.webview.Initialize(
      app.hwnd,
      app.uiVisual.Get(),
      app.dcompDevice.Get(),
      app.uiDistDir,
      app.devUrlOverride,
      [&app](const std::string& msg) { app.HandleUiBridgeMessage(msg); });
  ShowWindow(app.hwnd, nCmdShow);
  UpdateWindow(app.hwnd);

  using clock = std::chrono::steady_clock;
  auto prevTime = clock::now();
  auto lastStatusBroadcast = prevTime;
  std::unordered_map<std::string, float> vtsSampled;

  MSG msg = {};
  while (app.running) {
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) {
        app.running = false;
        break;
      }
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    if (!app.running) break;

    const auto now = clock::now();
    float dt = std::chrono::duration<float>(now - prevTime).count();
    prevTime = now;
    if (dt <= 0.0f) dt = 1.0f / 240.0f;
    app.currentFps = app.currentFps * 0.92f + (1.0f / std::max(0.001f, dt)) * 0.08f;

    int hotkey = -1;
    nlohmann::json vtsTelemetry;
    const bool vtsLive = app.vts.SampleParameters(dt, vtsSampled, &hotkey, &vtsTelemetry);
    app.rig.SetVtsParameters(vtsSampled, vtsLive);

    if (app.webview.IsReady()) {
      nlohmann::json rawPkt;
      if (app.vts.ConsumeLatestRawPacketJson(rawPkt)) {
        nlohmann::json ev = {{"type", "vts:tracking"}, {"packet", std::move(rawPkt)}};
        app.webview.PostJsonMessage(ev.dump());
      }
      if (hotkey >= 1 && hotkey <= 8) {
        nlohmann::json hk = {{"type", "vts:hotkey"}, {"hotkey", hotkey}};
        app.webview.PostJsonMessage(hk.dump());
      }
      if (std::chrono::duration<float>(now - lastStatusBroadcast).count() >= 0.5f) {
        lastStatusBroadcast = now;
        app.PushNativeStatusToUi();
      }
    }

    app.rig.UpdateAndRender(dt, app.backbufferRtv.Get(), app.width, app.height);
    app.swapChain->Present(1, 0);
  }

  app.webview.Shutdown();
  app.rig.Shutdown();
  app.backbufferRtv.Reset();
  app.swapChain.Reset();
  app.uiVisual.Reset();
  app.rigVisual.Reset();
  app.rootVisual.Reset();
  app.dcompTarget.Reset();
  app.dcompDevice.Reset();
  app.d3dContext.Reset();
  app.d3dDevice.Reset();

  CoUninitialize();
  return 0;
}
