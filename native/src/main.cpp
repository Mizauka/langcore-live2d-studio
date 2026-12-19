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

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "cubism_engine.hpp"
#include "vts_udp_tracker.hpp"
#include "webview_overlay.hpp"

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

namespace {

std::wstring Utf8ToWide(const std::string& s) {
  if (s.empty()) return {};
  int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  if (len <= 0) return {};
  std::wstring out(static_cast<size_t>(len), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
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

struct AppContext {
  HWND hwnd = nullptr;
  uint32_t width = 1360;
  uint32_t height = 860;
  bool running = true;
  bool headlessSmokeTest = false;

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
  ComPtr<IDCompositionVisual> cubismVisual;
  ComPtr<IDCompositionVisual> uiVisual;

  qitide::NativeCubismEngine cubism;
  qitide::VtsUdpTracker vts;
  qitide::WebViewOverlay webview;
  qitide::NativeViewConfig viewCfg;

  float currentFps = 60.0f;

  bool CreateD3D11AndComposition() {
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL createdLevel = D3D_FEATURE_LEVEL_11_0;

    HRESULT hr = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        flags,
        levels,
        ARRAYSIZE(levels),
        D3D11_SDK_VERSION,
        &d3dDevice,
        &createdLevel,
        &d3dContext);
    if (FAILED(hr)) {
      hr = D3D11CreateDevice(
          nullptr,
          D3D_DRIVER_TYPE_WARP,
          nullptr,
          flags,
          levels,
          ARRAYSIZE(levels),
          D3D11_SDK_VERSION,
          &d3dDevice,
          &createdLevel,
          &d3dContext);
      if (FAILED(hr)) return false;
    }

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

    hr = factory2->CreateSwapChainForComposition(d3dDevice.Get(), &scDesc, nullptr, &swapChain);
    if (FAILED(hr) || !swapChain) return false;

    if (!RecreateRenderTargetView()) return false;

    hr = DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&dcompDevice));
    if (FAILED(hr) || !dcompDevice) return false;

    hr = dcompDevice->CreateTargetForHwnd(hwnd, TRUE, &dcompTarget);
    if (FAILED(hr) || !dcompTarget) return false;

    dcompDevice->CreateVisual(&rootVisual);
    dcompDevice->CreateVisual(&cubismVisual);
    dcompDevice->CreateVisual(&uiVisual);

    cubismVisual->SetContent(swapChain.Get());
    // Layer order: Bottom = D3D11 Pure C++ Cubism SwapChain; Top = Transparent WebView2 React UI
    rootVisual->AddVisual(cubismVisual.Get(), FALSE, nullptr);
    rootVisual->AddVisual(uiVisual.Get(), TRUE, cubismVisual.Get());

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
    cubism.OnResize(width, height);
    webview.Resize(static_cast<int>(width), static_cast<int>(height));
    if (dcompDevice) dcompDevice->Commit();
  }

  void PushNativeStatusToUi() {
    if (!webview.IsReady()) return;
    nlohmann::json msg = {
        {"type", "native:status"},
        {"cubism", cubism.GetStatusJson(currentFps)},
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
        {L"Live2D Cubism Model (*.model3.json)", L"*.model3.json"},
        {L"All Files (*.*)", L"*.*"},
    };
    dlg->SetFileTypes(ARRAYSIZE(filters), filters);
    dlg->SetTitle(L"选择 Live2D Cubism 模型 (.model3.json)");
    if (SUCCEEDED(dlg->Show(hwnd))) {
      ComPtr<IShellItem> item;
      if (SUCCEEDED(dlg->GetResult(&item)) && item) {
        PWSTR filePath = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &filePath)) && filePath) {
          fs::path p(filePath);
          CoTaskMemFree(filePath);
          std::string err;
          bool ok = cubism.LoadModelFromFile(p, &err);
          PushNativeStatusToUi();
          if (webview.IsReady()) {
            nlohmann::json res = {
                {"type", "native:model-load-result"},
                {"ok", ok},
                {"error", err},
                {"cubism", cubism.GetStatusJson(currentFps)},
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
          if (it.value().is_number()) {
            patch[it.key()] = it.value().get<float>();
          }
        }
        cubism.SetParametersPatch(patch, type == "params:frame");
      }
      return;
    }

    if (type == "expression:set") {
      cubism.SetExpression(j.value("id", "default"));
      return;
    }

    if (type == "ear:twitch") {
      cubism.TriggerEarTwitch(j.value("side", "both"), j.value("strength", 1.0f));
      return;
    }

    if (type == "tail:wag") {
      cubism.TriggerTailWag(j.value("strength", 1.0f));
      return;
    }

    if (type == "parts:update") {
      if (j.contains("parts") && j["parts"].is_object()) {
        std::unordered_map<std::string, std::pair<bool, float>> patch;
        for (auto it = j["parts"].begin(); it != j["parts"].end(); ++it) {
          if (!it.value().is_object()) continue;
          const bool vis = it.value().value("visible", true);
          const float op = it.value().value("opacity", 1.0f);
          patch[it.key()] = {vis, op};
        }
        cubism.SetPartVisibilityPatch(patch);
      }
      return;
    }

    if (type == "physics:config") {
      qitide::NativePhysicsConfig pc;
      pc.enabled = j.value("enabled", true);
      pc.hairStiffness = j.value("hairStiffness", 1.0f);
      pc.hairDamping = j.value("hairDamping", 0.72f);
      pc.clothIntensity = j.value("clothIntensity", 1.15f);
      pc.earBounce = j.value("earBounce", 1.1f);
      pc.bustIntensity = j.value("bustIntensity", 1.0f);
      pc.breathEnabled = j.value("breathEnabled", true);
      pc.breathSpeed = j.value("breathSpeed", 1.0f);
      pc.breathAmp = j.value("breathAmp", 1.0f);
      pc.autoBlink = j.value("autoBlink", true);
      pc.blinkInterval = j.value("blinkInterval", 3.4f);
      cubism.SetPhysicsConfig(pc);
      return;
    }

    if (type == "physics:reset") {
      cubism.ResetPhysics();
      return;
    }

    if (type == "view:update") {
      viewCfg.zoom = j.value("zoom", viewCfg.zoom);
      viewCfg.panX = j.value("panX", viewCfg.panX);
      viewCfg.panY = j.value("panY", viewCfg.panY);
      const std::string bgStyle = j.value("backgroundStyle", "studio");
      viewCfg.transparentBg = (bgStyle == "transparent") || j.value("transparent", false);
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
      cubism.SetViewConfig(viewCfg);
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
        bool ok = cubism.LoadModelFromFile(fs::u8path(pathUtf8), &err);
        nlohmann::json res = {
            {"type", "native:model-load-result"},
            {"ok", ok},
            {"error", err},
            {"cubism", cubism.GetStatusJson(currentFps)},
        };
        webview.PostJsonMessage(res.dump());
      }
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
      cubism.SetVtsParameters({}, false);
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
      tc.smoothing = j.value("smoothing", 0.42f);
      tc.headSensitivity = j.value("headSensitivity", 1.0f);
      tc.eyeSensitivity = j.value("eyeSensitivity", 1.0f);
      tc.mouthSensitivity = j.value("mouthSensitivity", 1.0f);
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

}  // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  AppContext app;

  wchar_t exePathBuf[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, exePathBuf, MAX_PATH);
  app.exeDir = fs::path(exePathBuf).parent_path();

  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (argv) {
    for (int i = 1; i < argc; ++i) {
      std::wstring arg(argv[i]);
      if (arg.rfind(L"--url=", 0) == 0) {
        app.devUrlOverride = arg.substr(6);
      } else if (arg.rfind(L"--model=", 0) == 0) {
        app.initialModelArg = fs::path(arg.substr(8));
      } else if (arg.rfind(L"--ui=", 0) == 0) {
        app.uiDistDir = fs::path(arg.substr(5));
      } else if (arg == L"--smoke-test") {
        app.headlessSmokeTest = true;
      }
    }
    LocalFree(argv);
  }

  if (app.uiDistDir.empty()) {
    app.uiDistDir = ResolveUiDistDirectory(app.exeDir);
  }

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
      L"亓月 QiTide Studio — Native Cubism SDK (C++ / Direct3D 11)",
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

  app.cubism.Initialize(app.d3dDevice.Get(), app.d3dContext.Get(), app.exeDir.wstring(), app.width, app.height);
  app.cubism.AutoDiscoverAndLoadModel(app.initialModelArg);

  if (!app.headlessSmokeTest) {
    app.webview.Initialize(
        app.hwnd,
        app.uiVisual.Get(),
        app.dcompDevice.Get(),
        app.uiDistDir,
        app.devUrlOverride,
        [&app](const std::string& msg) { app.HandleUiBridgeMessage(msg); });
    ShowWindow(app.hwnd, nCmdShow);
    UpdateWindow(app.hwnd);
  }

  using clock = std::chrono::steady_clock;
  auto prevTime = clock::now();
  auto lastStatusBroadcast = prevTime;
  int smokeFrames = 0;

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

    // Sample C++ native iPhone VTS UDP ARKit 52 stream directly on render thread
    int hotkey = -1;
    nlohmann::json vtsTelemetry;
    const bool vtsLive = app.vts.SampleParameters(dt, vtsSampled, &hotkey, &vtsTelemetry);
    app.cubism.SetVtsParameters(vtsSampled, vtsLive);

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

    app.cubism.UpdateAndRender(dt, app.backbufferRtv.Get(), app.width, app.height);
    app.swapChain->Present(1, 0);

    if (app.headlessSmokeTest && ++smokeFrames >= 5) {
      nlohmann::json report = {
          {"cubism", app.cubism.GetStatusJson(app.currentFps)},
          {"vts", app.vts.GetStatusJson()},
      };
      const std::string dump = report.dump(2) + "\n";
      std::ofstream ofs(app.exeDir / L"smoke-report.json", std::ios::binary);
      if (ofs) ofs.write(dump.data(), static_cast<std::streamsize>(dump.size()));
      app.running = false;
    }
  }

  app.webview.Shutdown();
  app.cubism.Shutdown();
  app.backbufferRtv.Reset();
  app.swapChain.Reset();
  app.uiVisual.Reset();
  app.cubismVisual.Reset();
  app.rootVisual.Reset();
  app.dcompTarget.Reset();
  app.dcompDevice.Reset();
  app.d3dContext.Reset();
  app.d3dDevice.Reset();

  CoUninitialize();
  return 0;
}
