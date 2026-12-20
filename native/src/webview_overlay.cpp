#include "webview_overlay.hpp"

#include <shlobj.h>
#include <windowsx.h>

#include <atomic>
#include <utility>

namespace fs = std::filesystem;

namespace qitide {

namespace {

std::wstring Utf8ToWide(const std::string& s) {
  if (s.empty()) return {};
  int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  if (len <= 0) return {};
  std::wstring out(static_cast<size_t>(len), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
  return out;
}

std::string WideToUtf8(const wchar_t* w) {
  if (!w || !w[0]) return {};
  int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  if (len <= 1) return {};
  std::string out(static_cast<size_t>(len - 1), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), len - 1, nullptr, nullptr);
  return out;
}

/** Lightweight zero-ATL COM callback helper for WebView2 async handlers. */
template <typename InterfaceT, typename FnT>
class ComCallback final : public InterfaceT {
 public:
  explicit ComCallback(FnT&& fn) : fn_(std::forward<FnT>(fn)) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
    if (!ppvObject) return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(InterfaceT)) {
      *ppvObject = static_cast<InterfaceT*>(this);
      AddRef();
      return S_OK;
    }
    *ppvObject = nullptr;
    return E_NOINTERFACE;
  }

  ULONG STDMETHODCALLTYPE AddRef() override {
    return ++refCount_;
  }

  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG n = --refCount_;
    if (n == 0) delete this;
    return n;
  }

  template <typename... Args>
  HRESULT InvokeImpl(Args... args) {
    return fn_(args...);
  }

  // Overloads matching the WebView2 handler signatures we register
  HRESULT STDMETHODCALLTYPE Invoke(HRESULT result, ICoreWebView2Environment* env) {
    if constexpr (std::is_invocable_r_v<HRESULT, FnT, HRESULT, ICoreWebView2Environment*>) {
      return fn_(result, env);
    }
    return E_NOTIMPL;
  }

  HRESULT STDMETHODCALLTYPE Invoke(HRESULT result, ICoreWebView2CompositionController* ctrl) {
    if constexpr (std::is_invocable_r_v<HRESULT, FnT, HRESULT, ICoreWebView2CompositionController*>) {
      return fn_(result, ctrl);
    }
    return E_NOTIMPL;
  }

  HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, ICoreWebView2WebMessageReceivedEventArgs* args) {
    if constexpr (std::is_invocable_r_v<HRESULT, FnT, ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs*>) {
      return fn_(sender, args);
    }
    return E_NOTIMPL;
  }

  HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2CompositionController* sender, IUnknown* args) {
    if constexpr (std::is_invocable_r_v<HRESULT, FnT, ICoreWebView2CompositionController*, IUnknown*>) {
      return fn_(sender, args);
    }
    return E_NOTIMPL;
  }

 private:
  std::atomic<ULONG> refCount_{1};
  FnT fn_;
};

template <typename InterfaceT, typename FnT>
Microsoft::WRL::ComPtr<InterfaceT> MakeComCallback(FnT&& fn) {
  Microsoft::WRL::ComPtr<InterfaceT> ptr;
  ptr.Attach(new ComCallback<InterfaceT, std::decay_t<FnT>>(std::forward<FnT>(fn)));
  return ptr;
}

COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS ExtractVirtualKeys(WPARAM wParam) {
  UINT keys = COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_NONE;
  const WORD fwKeys = GET_KEYSTATE_WPARAM(wParam);
  if (fwKeys & MK_LBUTTON) keys |= COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_LEFT_BUTTON;
  if (fwKeys & MK_RBUTTON) keys |= COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_RIGHT_BUTTON;
  if (fwKeys & MK_MBUTTON) keys |= COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_MIDDLE_BUTTON;
  if (fwKeys & MK_SHIFT) keys |= COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_SHIFT;
  if (fwKeys & MK_CONTROL) keys |= COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_CONTROL;
  if (fwKeys & MK_XBUTTON1) keys |= COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_X_BUTTON1;
  if (fwKeys & MK_XBUTTON2) keys |= COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_X_BUTTON2;
  return static_cast<COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS>(keys);
}

}  // namespace

WebViewOverlay::~WebViewOverlay() {
  Shutdown();
}

bool WebViewOverlay::Initialize(
    HWND hwnd,
    IDCompositionVisual* targetVisual,
    IDCompositionDevice* dcompDevice,
    const fs::path& uiDistDir,
    const std::wstring& devUrlOverride,
    MessageHandler onMessage) {
  hwnd_ = hwnd;
  targetVisual_ = targetVisual;
  dcompDevice_ = dcompDevice;
  uiDistDir_ = uiDistDir;
  devUrlOverride_ = devUrlOverride;
  onMessage_ = std::move(onMessage);
  currentCursor_ = LoadCursorW(nullptr, IDC_ARROW);

  wchar_t localAppData[MAX_PATH] = {};
  fs::path userDataDir;
  if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, localAppData))) {
    userDataDir = fs::path(localAppData) / L"QiTideNativeStudio" / L"WebView2";
  } else {
    userDataDir = fs::temp_directory_path() / L"QiTideNativeStudio_WebView2";
  }
  std::error_code ec;
  fs::create_directories(userDataDir, ec);

  auto envHandler = MakeComCallback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
      [this](HRESULT result, ICoreWebView2Environment* env) -> HRESULT {
        if (FAILED(result) || !env) return result;
        env_ = env;

        Microsoft::WRL::ComPtr<ICoreWebView2Environment3> env3;
        HRESULT hr = env_->QueryInterface(IID_PPV_ARGS(&env3));
        if (FAILED(hr) || !env3) return hr;

        auto ctrlHandler = MakeComCallback<ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler>(
            [this](HRESULT ctrlRes, ICoreWebView2CompositionController* compCtrl) -> HRESULT {
              if (FAILED(ctrlRes) || !compCtrl) return ctrlRes;
              compController_ = compCtrl;
              compController_->QueryInterface(IID_PPV_ARGS(&controller_));
              if (!controller_) return E_FAIL;

              // Transparent WebView2 surface so D3D11 Cubism render shines through 100% cleanly!
              Microsoft::WRL::ComPtr<ICoreWebView2Controller2> ctrl2;
              if (SUCCEEDED(controller_->QueryInterface(IID_PPV_ARGS(&ctrl2))) && ctrl2) {
                COREWEBVIEW2_COLOR transparent = {0, 0, 0, 0};
                ctrl2->put_DefaultBackgroundColor(transparent);
              }

              compController_->put_RootVisualTarget(targetVisual_.Get());
              if (dcompDevice_) {
                dcompDevice_->Commit();
              }

              RECT rc = {};
              GetClientRect(hwnd_, &rc);
              controller_->put_Bounds(rc);
              controller_->put_IsVisible(TRUE);

              auto cursorHandler = MakeComCallback<ICoreWebView2CursorChangedEventHandler>(
                  [this](ICoreWebView2CompositionController* sender, IUnknown*) -> HRESULT {
                    HCURSOR cur = nullptr;
                    if (SUCCEEDED(sender->get_Cursor(&cur)) && cur) {
                      currentCursor_ = cur;
                      SetCursor(cur);
                    }
                    return S_OK;
                  });
              EventRegistrationToken cursorToken = {};
              compController_->add_CursorChanged(cursorHandler.Get(), &cursorToken);

              controller_->get_CoreWebView2(&webview_);
              if (!webview_) return E_FAIL;

              Microsoft::WRL::ComPtr<ICoreWebView2Settings> settings;
              if (SUCCEEDED(webview_->get_Settings(&settings)) && settings) {
                settings->put_IsStatusBarEnabled(FALSE);
                settings->put_AreDevToolsEnabled(TRUE);
                settings->put_IsWebMessageEnabled(TRUE);
              }

              // Inject early flag before any module executes so React detects native mode synchronously!
              Microsoft::WRL::ComPtr<ICoreWebView2_2> webview2;
              webview_->add_WebMessageReceived(
                  MakeComCallback<ICoreWebView2WebMessageReceivedEventHandler>(
                      [this](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                        if (!args || !onMessage_) return S_OK;
                        LPWSTR rawStr = nullptr;
                        if (SUCCEEDED(args->TryGetWebMessageAsString(&rawStr)) && rawStr) {
                          std::string msg = WideToUtf8(rawStr);
                          CoTaskMemFree(rawStr);
                          onMessage_(msg);
                          return S_OK;
                        }
                        if (SUCCEEDED(args->get_WebMessageAsJson(&rawStr)) && rawStr) {
                          std::string msg = WideToUtf8(rawStr);
                          CoTaskMemFree(rawStr);
                          onMessage_(msg);
                        }
                        return S_OK;
                      })
                      .Get(),
                  nullptr);

              webview_->AddScriptToExecuteOnDocumentCreated(
                  L"window.__QITIDE_NATIVE_CUBISM__ = true; "
                  L"document.documentElement.style.background = 'transparent';",
                  nullptr);

              ready_ = true;

              if (!devUrlOverride_.empty()) {
                webview_->Navigate(devUrlOverride_.c_str());
              } else {
                Microsoft::WRL::ComPtr<ICoreWebView2_3> webview3;
                if (SUCCEEDED(webview_->QueryInterface(IID_PPV_ARGS(&webview3))) && webview3) {
                  webview3->SetVirtualHostNameToFolderMapping(
                      L"qitide.studio",
                      uiDistDir_.wstring().c_str(),
                      COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
                  webview_->Navigate(L"https://qitide.studio/index.html?native=1");
                }
              }
              return S_OK;
            });

        return env3->CreateCoreWebView2CompositionController(hwnd_, ctrlHandler.Get());
      });

  HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
      nullptr,
      userDataDir.wstring().c_str(),
      nullptr,
      envHandler.Get());
  return SUCCEEDED(hr);
}

void WebViewOverlay::Shutdown() {
  ready_ = false;
  if (compController_) {
    compController_->put_RootVisualTarget(nullptr);
  }
  if (controller_) {
    controller_->Close();
  }
  webview_.Reset();
  controller_.Reset();
  compController_.Reset();
  env_.Reset();
  targetVisual_.Reset();
  dcompDevice_.Reset();
}

void WebViewOverlay::Resize(int width, int height) {
  if (!controller_) return;
  RECT rc = {0, 0, std::max(1, width), std::max(1, height)};
  controller_->put_Bounds(rc);
}

void WebViewOverlay::PostJsonMessage(const std::string& jsonUtf8) {
  if (!ready_ || !webview_) return;
  const std::wstring wide = Utf8ToWide(jsonUtf8);
  if (!wide.empty()) {
    webview_->PostWebMessageAsJson(wide.c_str());
  }
}

bool WebViewOverlay::HandleWindowMessage(UINT msg, WPARAM wParam, LPARAM lParam, LRESULT* outResult) {
  if (msg == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT && currentCursor_) {
    SetCursor(currentCursor_);
    if (outResult) *outResult = TRUE;
    return true;
  }

  if (!compController_) return false;

  if ((msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) || msg == WM_MOUSELEAVE) {
    if (msg == WM_MOUSEMOVE && !trackingMouseLeave_) {
      TRACKMOUSEEVENT tme = {};
      tme.cbSize = sizeof(tme);
      tme.dwFlags = TME_LEAVE;
      tme.hwndTrack = hwnd_;
      TrackMouseEvent(&tme);
      trackingMouseLeave_ = true;
    }

    if (msg == WM_MOUSELEAVE) {
      trackingMouseLeave_ = false;
      POINT pt = {0, 0};
      compController_->SendMouseInput(
          COREWEBVIEW2_MOUSE_EVENT_KIND_LEAVE,
          COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_NONE,
          0,
          pt);
      if (outResult) *outResult = 0;
      return true;
    }

    POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    if (msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL) {
      ScreenToClient(hwnd_, &pt);
    }

    UINT32 mouseData = 0;
    COREWEBVIEW2_MOUSE_EVENT_KIND kind;
    bool hasKind = true;

    switch (msg) {
      case WM_MOUSEMOVE:
        kind = COREWEBVIEW2_MOUSE_EVENT_KIND_MOVE;
        break;
      case WM_LBUTTONDOWN:
        SetCapture(hwnd_);
        if (controller_) controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        kind = COREWEBVIEW2_MOUSE_EVENT_KIND_LEFT_BUTTON_DOWN;
        break;
      case WM_LBUTTONUP:
        kind = COREWEBVIEW2_MOUSE_EVENT_KIND_LEFT_BUTTON_UP;
        if ((wParam & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON)) == 0) ReleaseCapture();
        break;
      case WM_LBUTTONDBLCLK:
        kind = COREWEBVIEW2_MOUSE_EVENT_KIND_LEFT_BUTTON_DOUBLE_CLICK;
        break;
      case WM_RBUTTONDOWN:
        SetCapture(hwnd_);
        if (controller_) controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        kind = COREWEBVIEW2_MOUSE_EVENT_KIND_RIGHT_BUTTON_DOWN;
        break;
      case WM_RBUTTONUP:
        kind = COREWEBVIEW2_MOUSE_EVENT_KIND_RIGHT_BUTTON_UP;
        if ((wParam & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON)) == 0) ReleaseCapture();
        break;
      case WM_RBUTTONDBLCLK:
        kind = COREWEBVIEW2_MOUSE_EVENT_KIND_RIGHT_BUTTON_DOUBLE_CLICK;
        break;
      case WM_MBUTTONDOWN:
        SetCapture(hwnd_);
        kind = COREWEBVIEW2_MOUSE_EVENT_KIND_MIDDLE_BUTTON_DOWN;
        break;
      case WM_MBUTTONUP:
        kind = COREWEBVIEW2_MOUSE_EVENT_KIND_MIDDLE_BUTTON_UP;
        if ((wParam & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON)) == 0) ReleaseCapture();
        break;
      case WM_MBUTTONDBLCLK:
        kind = COREWEBVIEW2_MOUSE_EVENT_KIND_MIDDLE_BUTTON_DOUBLE_CLICK;
        break;
      case WM_XBUTTONDOWN:
        kind = COREWEBVIEW2_MOUSE_EVENT_KIND_X_BUTTON_DOWN;
        mouseData = GET_XBUTTON_WPARAM(wParam);
        break;
      case WM_XBUTTONUP:
        kind = COREWEBVIEW2_MOUSE_EVENT_KIND_X_BUTTON_UP;
        mouseData = GET_XBUTTON_WPARAM(wParam);
        break;
      case WM_XBUTTONDBLCLK:
        kind = COREWEBVIEW2_MOUSE_EVENT_KIND_X_BUTTON_DOUBLE_CLICK;
        mouseData = GET_XBUTTON_WPARAM(wParam);
        break;
      case WM_MOUSEWHEEL:
        kind = COREWEBVIEW2_MOUSE_EVENT_KIND_WHEEL;
        mouseData = static_cast<UINT32>(GET_WHEEL_DELTA_WPARAM(wParam));
        break;
      case WM_MOUSEHWHEEL:
        kind = COREWEBVIEW2_MOUSE_EVENT_KIND_HORIZONTAL_WHEEL;
        mouseData = static_cast<UINT32>(GET_WHEEL_DELTA_WPARAM(wParam));
        break;
      default:
        hasKind = false;
        break;
    }

    if (hasKind) {
      compController_->SendMouseInput(kind, ExtractVirtualKeys(wParam), mouseData, pt);
      if (outResult) *outResult = 0;
      return true;
    }
  }

  return false;
}

}  // namespace qitide
