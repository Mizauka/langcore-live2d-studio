#include "flutter_window.h"

#include <dwmapi.h>
#include <flutter/plugin_registrar_windows.h>
#include <flutter/standard_method_codec.h>
#include <shellapi.h>

#include <cstdio>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "flutter/generated_plugin_registrant.h"

namespace {

std::optional<std::string> ReadWindowsAccentHex() {
  DWORD accent_abgr = 0;
  DWORD size = sizeof(accent_abgr);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM",
                   L"AccentColor", RRF_RT_REG_DWORD, nullptr, &accent_abgr,
                   &size) == ERROR_SUCCESS) {
    unsigned int r = accent_abgr & 0xFF;
    unsigned int g = (accent_abgr >> 8) & 0xFF;
    unsigned int b = (accent_abgr >> 16) & 0xFF;
    char buf[8];
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", r, g, b);
    return std::string(buf);
  }
  DWORD colorization = 0;
  BOOL opaque = FALSE;
  if (SUCCEEDED(DwmGetColorizationColor(&colorization, &opaque))) {
    unsigned int r = (colorization >> 16) & 0xFF;
    unsigned int g = (colorization >> 8) & 0xFF;
    unsigned int b = colorization & 0xFF;
    char buf[8];
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", r, g, b);
    return std::string(buf);
  }
  return std::nullopt;
}

std::string WidePathToUtf8(const std::wstring& w) {
  if (w.empty()) return {};
  const int needed = WideCharToMultiByte(
      CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  if (needed <= 0) return {};
  std::string out(static_cast<size_t>(needed), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                      out.data(), needed, nullptr, nullptr);
  return out;
}

}  // namespace

FlutterWindow::FlutterWindow(const flutter::DartProject& project)
    : project_(project) {}

FlutterWindow::~FlutterWindow() {}

void FlutterWindow::NotifyMaximizedChanged(bool maximized) {
  if (!window_channel_) return;
  window_channel_->InvokeMethod(
      "onMaximizedChanged",
      std::make_unique<flutter::EncodableValue>(maximized));
}

bool FlutterWindow::OnCreate() {
  if (!Win32Window::OnCreate()) {
    return false;
  }

  RECT frame = GetClientArea();
  flutter_controller_ = std::make_unique<flutter::FlutterViewController>(
      frame.right - frame.left, frame.bottom - frame.top, project_);
  if (!flutter_controller_->engine() || !flutter_controller_->view()) {
    return false;
  }

  RegisterPlugins(flutter_controller_->engine());
  SetChildContent(flutter_controller_->view()->GetNativeWindow());

  // 1. Register Pure C++20 Direct3D 11 LangRig Engine + DXGI Shared Texture
  auto* registrar =
      flutter::PluginRegistrarManager::GetInstance()
          ->GetRegistrar<flutter::PluginRegistrarWindows>(
              flutter_controller_->engine()->GetRegistrarForPlugin(
                  "LangRigFlutterBridge"));
  if (registrar) {
    IDXGIAdapter* adapter = nullptr;
    flutter_controller_->engine()->GetGraphicsAdapter(&adapter);
    langrig_bridge_ = std::make_unique<LangRigFlutterBridge>(
        GetHandle(), flutter_controller_->view()->GetNativeWindow(),
        registrar->messenger(), registrar->texture_registrar(),
        adapter);
    if (adapter) {
      adapter->Release();
    }
  }

  // 2. Valance frameless Windows chrome channel ("valence/window")
  window_channel_ =
      std::make_unique<flutter::MethodChannel<flutter::EncodableValue>>(
          flutter_controller_->engine()->messenger(), "valence/window",
          &flutter::StandardMethodCodec::GetInstance());
  window_channel_->SetMethodCallHandler(
      [this](const flutter::MethodCall<flutter::EncodableValue>& call,
             std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>>
                 result) {
        const std::string& method = call.method_name();
        HWND window = GetHandle();
        if (method == "startDragging") {
          ReleaseCapture();
          SendMessageW(window, WM_SYSCOMMAND, SC_MOVE | HTCAPTION, 0);
          result->Success();
        } else if (method == "minimize") {
          if (!IsMinimizedWindow(window)) {
            PostMessageW(window, WM_SYSCOMMAND, SC_MINIMIZE, 0);
          }
          result->Success();
        } else if (method == "toggleMaximize") {
          const bool was_max = IsMaximizedWindow(window);
          PostMessageW(window, WM_SYSCOMMAND,
                       was_max ? SC_RESTORE : SC_MAXIMIZE, 0);
          result->Success(flutter::EncodableValue(!was_max));
        } else if (method == "isMaximized") {
          result->Success(flutter::EncodableValue(IsMaximizedWindow(window)));
        } else if (method == "close") {
          PostMessageW(window, WM_CLOSE, 0, 0);
          result->Success();
        } else if (method == "startResize") {
          const auto* edge = std::get_if<int32_t>(call.arguments());
          if (edge == nullptr) {
            result->Error("bad_args", "Missing resize edge");
            return;
          }
          ReleaseCapture();
          SendMessageW(window, WM_NCLBUTTONDOWN, *edge, 0);
          result->Success();
        } else if (method == "syncTheme") {
          if (const auto* map =
                  std::get_if<flutter::EncodableMap>(call.arguments())) {
            bool is_dark = false;
            COLORREF bg = RGB(246, 248, 250);
            auto dark_it = map->find(flutter::EncodableValue("dark"));
            if (dark_it != map->end()) {
              if (const auto* b = std::get_if<bool>(&dark_it->second)) {
                is_dark = *b;
              }
            }
            auto bg_it = map->find(flutter::EncodableValue("bgColor"));
            if (bg_it != map->end()) {
              int64_t argb = 0;
              if (const auto* v32 = std::get_if<int32_t>(&bg_it->second)) {
                argb = static_cast<uint32_t>(*v32);
              } else if (const auto* v64 =
                             std::get_if<int64_t>(&bg_it->second)) {
                argb = *v64;
              }
              if (argb != 0) {
                BYTE r = static_cast<BYTE>((argb >> 16) & 0xFF);
                BYTE g = static_cast<BYTE>((argb >> 8) & 0xFF);
                BYTE b = static_cast<BYTE>(argb & 0xFF);
                bg = RGB(r, g, b);
              }
            }
            SetWindowAppearance(is_dark, bg);
          }
          result->Success();
        } else {
          result->NotImplemented();
        }
      });

  // 3. System accent color channel ("valence/system_theme")
  system_theme_channel_ =
      std::make_unique<flutter::MethodChannel<flutter::EncodableValue>>(
          flutter_controller_->engine()->messenger(), "valence/system_theme",
          &flutter::StandardMethodCodec::GetInstance());
  system_theme_channel_->SetMethodCallHandler(
      [](const flutter::MethodCall<flutter::EncodableValue>& call,
         std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>>
             result) {
        if (call.method_name() == "getSystemAccentColor") {
          auto hex = ReadWindowsAccentHex();
          if (hex.has_value()) {
            result->Success(flutter::EncodableValue(*hex));
          } else {
            result->Success();
          }
        } else {
          result->NotImplemented();
        }
      });

  flutter_controller_->engine()->SetNextFrameCallback([&]() {
    this->Show();
  });
  flutter_controller_->ForceRedraw();

  // Enable native Win32 drag-and-drop (.l2rig.json / .moc3 / .model3.json / Spine / .psd)
  ::DragAcceptFiles(GetHandle(), TRUE);
  ::ChangeWindowMessageFilterEx(GetHandle(), WM_DROPFILES, MSGFLT_ALLOW, nullptr);
  ::ChangeWindowMessageFilterEx(GetHandle(), 0x0049 /* WM_COPYGLOBALDATA */,
                                MSGFLT_ALLOW, nullptr);
  return true;
}

void FlutterWindow::OnDestroy() {
  if (langrig_bridge_) {
    langrig_bridge_->Shutdown();
    langrig_bridge_.reset();
  }
  window_channel_.reset();
  system_theme_channel_.reset();
  if (flutter_controller_) {
    flutter_controller_ = nullptr;
  }
  Win32Window::OnDestroy();
}

LRESULT FlutterWindow::MessageHandler(HWND hwnd, UINT const message,
                                      WPARAM const wparam,
                                      LPARAM const lparam) noexcept {
  if (message == kWmAppLangRigEvents) {
    if (langrig_bridge_) {
      langrig_bridge_->FlushUiEvents();
    }
    return 0;
  }

  if (flutter_controller_) {
    std::optional<LRESULT> result =
        flutter_controller_->HandleTopLevelWindowProc(hwnd, message, wparam,
                                                      lparam);
    if (result) {
      return *result;
    }
  }

  switch (message) {
    case WM_SIZE: {
      if (wparam != SIZE_MINIMIZED) {
        const bool is_max = IsMaximizedWindow(hwnd);
        if (is_max != last_maximized_) {
          last_maximized_ = is_max;
          ApplyFrameStyle(hwnd, !is_max);
          NotifyMaximizedChanged(is_max);
        }
      }
      break;
    }
    case WM_DROPFILES: {
      HDROP hdrop = reinterpret_cast<HDROP>(wparam);
      const UINT count = ::DragQueryFileW(hdrop, 0xFFFFFFFF, nullptr, 0);
      flutter::EncodableList paths;
      for (UINT i = 0; i < count; ++i) {
        const UINT len = ::DragQueryFileW(hdrop, i, nullptr, 0);
        if (len > 0) {
          std::wstring buf(static_cast<size_t>(len) + 1, L'\0');
          if (::DragQueryFileW(hdrop, i, buf.data(), len + 1) > 0) {
            buf.resize(len);
            std::string u8 = WidePathToUtf8(buf);
            if (!u8.empty()) {
              paths.emplace_back(std::move(u8));
            }
          }
        }
      }
      ::DragFinish(hdrop);
      if (window_channel_ && !paths.empty()) {
        window_channel_->InvokeMethod(
            "onFilesDropped",
            std::make_unique<flutter::EncodableValue>(std::move(paths)));
      }
      return 0;
    }
    case WM_FONTCHANGE:
      if (flutter_controller_) {
        flutter_controller_->engine()->ReloadSystemFonts();
      }
      break;
  }

  return Win32Window::MessageHandler(hwnd, message, wparam, lparam);
}
