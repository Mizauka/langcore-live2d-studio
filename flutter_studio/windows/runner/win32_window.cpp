#include "win32_window.h"

#include <dwmapi.h>
#include <flutter_windows.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "resource.h"

namespace {

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1
#define DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1 19
#endif

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif

#ifndef DWMWCP_DONOTROUND
#define DWMWCP_DONOTROUND 1
#endif

#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif

constexpr DWORD kWindows11Build = 22000;
constexpr const wchar_t kWindowClassName[] = L"FLUTTER_RUNNER_WIN32_WINDOW";
constexpr const wchar_t kGetPreferredBrightnessRegKey[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
constexpr const wchar_t kGetPreferredBrightnessRegValue[] =
    L"AppsUseLightTheme";

static int g_active_window_count = 0;

using EnableNonClientDpiScaling = BOOL __stdcall(HWND hwnd);
using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);

int ScaleRounded(int source, double scale_factor) {
  return static_cast<int>(std::lround(source * scale_factor));
}

void EnableFullDpiSupportIfAvailable(HWND hwnd) {
  HMODULE user32_module = LoadLibraryA("User32.dll");
  if (!user32_module) return;
  auto enable_non_client_dpi_scaling =
      reinterpret_cast<EnableNonClientDpiScaling*>(
          GetProcAddress(user32_module, "EnableNonClientDpiScaling"));
  if (enable_non_client_dpi_scaling != nullptr) {
    enable_non_client_dpi_scaling(hwnd);
  }
  FreeLibrary(user32_module);
}

UINT ShowCommandForWindow(HWND hwnd) {
  if (!hwnd) return SW_SHOWNORMAL;
  WINDOWPLACEMENT placement{};
  placement.length = sizeof(WINDOWPLACEMENT);
  if (!::GetWindowPlacement(hwnd, &placement)) return SW_SHOWNORMAL;
  return placement.showCmd;
}

}  // namespace

class WindowClassRegistrar {
 public:
  ~WindowClassRegistrar() = default;

  static WindowClassRegistrar* GetInstance() {
    if (!instance_) instance_ = new WindowClassRegistrar();
    return instance_;
  }

  const wchar_t* GetWindowClass();
  void UnregisterWindowClass();

 private:
  WindowClassRegistrar() = default;
  static WindowClassRegistrar* instance_;
  bool class_registered_ = false;
};

WindowClassRegistrar* WindowClassRegistrar::instance_ = nullptr;

const wchar_t* WindowClassRegistrar::GetWindowClass() {
  if (!class_registered_) {
    WNDCLASS window_class{};
    window_class.hCursor = LoadCursor(nullptr, IDC_ARROW);
    window_class.lpszClassName = kWindowClassName;
    window_class.style = CS_HREDRAW | CS_VREDRAW;
    window_class.hInstance = GetModuleHandle(nullptr);
    window_class.hIcon =
        LoadIcon(window_class.hInstance, MAKEINTRESOURCE(IDI_APP_ICON));
    window_class.lpfnWndProc = Win32Window::WndProc;
    RegisterClass(&window_class);
    class_registered_ = true;
  }
  return kWindowClassName;
}

void WindowClassRegistrar::UnregisterWindowClass() {
  UnregisterClass(kWindowClassName, nullptr);
  class_registered_ = false;
}

DWORD Win32Window::GetWindowsBuildNumber() {
  static const DWORD build = []() -> DWORD {
    HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) return 0;
    auto rtl_get_version = reinterpret_cast<RtlGetVersionFn>(
        ::GetProcAddress(ntdll, "RtlGetVersion"));
    if (!rtl_get_version) return 0;
    RTL_OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    if (rtl_get_version(&info) != 0) return 0;
    return info.dwBuildNumber;
  }();
  return build;
}

bool Win32Window::IsWindows11() {
  return GetWindowsBuildNumber() >= kWindows11Build;
}

bool Win32Window::IsMaximizedWindow(HWND hwnd) {
  return hwnd != nullptr &&
         (ShowCommandForWindow(hwnd) == SW_SHOWMAXIMIZED ||
          ::IsZoomed(hwnd) != 0);
}

bool Win32Window::IsMinimizedWindow(HWND hwnd) {
  return hwnd != nullptr &&
         (ShowCommandForWindow(hwnd) == SW_SHOWMINIMIZED ||
          ::IsIconic(hwnd) != 0);
}

RECT Win32Window::FrameInsets(HWND hwnd, DWORD style, DWORD ex_style) {
  RECT frame{0, 0, 0, 0};
  const UINT dpi = hwnd ? ::GetDpiForWindow(hwnd) : 96;
  ::AdjustWindowRectExForDpi(&frame, style, FALSE, ex_style,
                              dpi > 0 ? dpi : 96);
  return frame;
}

Win32Window::Win32Window() {
  ++g_active_window_count;
  bg_brush_ = ::CreateSolidBrush(bg_color_);
}

Win32Window::~Win32Window() {
  --g_active_window_count;
  Destroy();
  if (bg_brush_) {
    ::DeleteObject(bg_brush_);
    bg_brush_ = nullptr;
  }
}

bool Win32Window::Create(const std::wstring& title,
                         const Point& origin,
                         const Size& size) {
  const POINT target_point = {static_cast<LONG>(origin.x),
                              static_cast<LONG>(origin.y)};
  HMONITOR monitor = MonitorFromPoint(target_point, MONITOR_DEFAULTTONEAREST);
  UINT dpi = FlutterDesktopGetDpiForMonitor(monitor);
  double scale_factor = dpi > 0 ? dpi / 96.0 : 1.0;

  const int left = ScaleRounded(origin.x, scale_factor);
  const int top = ScaleRounded(origin.y, scale_factor);
  const int width = ScaleRounded(static_cast<int>(size.width), scale_factor);
  const int height = ScaleRounded(static_cast<int>(size.height), scale_factor);
  RECT bounds{left, top, left + width, top + height};
  return CreateWithPhysicalRect(title, bounds);
}

bool Win32Window::CreateWithPhysicalRect(const std::wstring& title,
                                         const RECT& bounds) {
  Destroy();

  const wchar_t* window_class =
      WindowClassRegistrar::GetInstance()->GetWindowClass();

  const int width = (std::max)(1L, bounds.right - bounds.left);
  const int height = (std::max)(1L, bounds.bottom - bounds.top);

  HWND window = CreateWindow(
      window_class, title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
      bounds.left, bounds.top, width, height, nullptr, nullptr,
      GetModuleHandle(nullptr), this);
  if (!window) return false;

  UpdateTheme(window);
  ApplyFrameStyle(window, true);
  return OnCreate();
}

bool Win32Window::Show() { return ShowWithCommand(SW_SHOWNORMAL); }

bool Win32Window::ShowWithCommand(int show_command) {
  if (!window_handle_) return false;
  return ::ShowWindow(window_handle_, show_command) != FALSE;
}

int Win32Window::TopBorderHeight(HWND hwnd) const {
  if (!hwnd || IsWindows11() || IsMaximizedWindow(hwnd)) return 0;
  const DWORD style = static_cast<DWORD>(::GetWindowLongPtrW(hwnd, GWL_STYLE));
  return (style & WS_THICKFRAME) != 0 ? 1 : 0;
}

void Win32Window::PlaceChildContent() {
  if (!window_handle_ || !child_content_ || IsMinimizedWindow(window_handle_)) {
    return;
  }
  RECT client = GetClientArea();
  const int border = TopBorderHeight(window_handle_);
  const int height = (std::max)(0L, client.bottom - border);
  ::MoveWindow(child_content_, 0, border, client.right, height, TRUE);
}

void Win32Window::ApplyFrameStyle(HWND hwnd, bool rounded_corners) {
  if (!hwnd) return;
  rounded_corners_ = rounded_corners;
  const DWORD build = GetWindowsBuildNumber();

  MARGINS margins = {0, 0, 0, 0};
  if (!IsWindows11()) {
    const RECT frame = FrameInsets(hwnd, WS_OVERLAPPEDWINDOW, 0);
    margins.cyTopHeight = -frame.top;
  }
  ::DwmExtendFrameIntoClientArea(hwnd, &margins);

  if (IsWindows11()) {
    const int preference = rounded_corners ? DWMWCP_ROUND : DWMWCP_DONOTROUND;
    ::DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &preference,
                            sizeof(preference));
  }

  if (build >= 17763) {
    const DWORD attr = build >= 18985
                           ? DWMWA_USE_IMMERSIVE_DARK_MODE
                           : DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1;
    const BOOL enable_dark = dark_mode_ ? TRUE : FALSE;
    ::DwmSetWindowAttribute(hwnd, attr, &enable_dark, sizeof(enable_dark));
  }

  ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOMOVE | SWP_NOSIZE |
                     SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void Win32Window::SetWindowAppearance(bool dark_mode, COLORREF bg_color) {
  const bool dark_changed = !has_explicit_theme_ || (dark_mode_ != dark_mode);
  has_explicit_theme_ = true;
  dark_mode_ = dark_mode;

  if (bg_color_ != bg_color || !bg_brush_) {
    bg_color_ = bg_color;
    HBRUSH next_brush = ::CreateSolidBrush(bg_color_);
    if (next_brush) {
      if (bg_brush_) ::DeleteObject(bg_brush_);
      bg_brush_ = next_brush;
    }
  }

  if (window_handle_ && dark_changed) {
    const DWORD build = GetWindowsBuildNumber();
    if (build >= 17763) {
      const DWORD attr = build >= 18985
                             ? DWMWA_USE_IMMERSIVE_DARK_MODE
                             : DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1;
      const BOOL enable_dark = dark_mode_ ? TRUE : FALSE;
      ::DwmSetWindowAttribute(window_handle_, attr, &enable_dark,
                              sizeof(enable_dark));
    }
  }
}

LRESULT CALLBACK Win32Window::WndProc(HWND const window,
                                      UINT const message,
                                      WPARAM const wparam,
                                      LPARAM const lparam) noexcept {
  if (message == WM_NCCREATE) {
    auto window_struct = reinterpret_cast<CREATESTRUCT*>(lparam);
    SetWindowLongPtr(window, GWLP_USERDATA,
                     reinterpret_cast<LONG_PTR>(window_struct->lpCreateParams));
    auto that = static_cast<Win32Window*>(window_struct->lpCreateParams);
    EnableFullDpiSupportIfAvailable(window);
    that->window_handle_ = window;
  } else if (Win32Window* that = GetThisFromHandle(window)) {
    return that->MessageHandler(window, message, wparam, lparam);
  }
  return DefWindowProc(window, message, wparam, lparam);
}

LRESULT Win32Window::MessageHandler(HWND hwnd,
                                    UINT const message,
                                    WPARAM const wparam,
                                    LPARAM const lparam) noexcept {
  switch (message) {
    case WM_NCCALCSIZE: {
      if (wparam == TRUE) {
        const DWORD style =
            static_cast<DWORD>(::GetWindowLongPtrW(hwnd, GWL_STYLE));
        const DWORD ex_style =
            static_cast<DWORD>(::GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
        const RECT frame = FrameInsets(hwnd, style, ex_style);
        auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lparam);
        RECT& rect = params->rgrc[0];
        rect.left -= frame.left;
        rect.right -= frame.right;
        rect.bottom -= frame.bottom;
        if (IsMaximizedWindow(hwnd)) {
          rect.top += frame.bottom;
        } else if (IsWindows11()) {
          rect.top += 1;
        }
        return 0;
      }
      break;
    }

    case WM_NCACTIVATE:
      return TRUE;

    case WM_ERASEBKGND: {
      if (bg_brush_) {
        HDC dc = reinterpret_cast<HDC>(wparam);
        RECT client = GetClientArea();
        const int border = TopBorderHeight(hwnd);
        if (border > 0) {
          client.top = (std::min)(client.bottom, static_cast<LONG>(border));
        }
        if (client.top < client.bottom && client.left < client.right) {
          ::FillRect(dc, &client, bg_brush_);
        }
      }
      return 1;
    }

    case WM_PAINT: {
      const int border = TopBorderHeight(hwnd);
      if (border == 0) break;
      PAINTSTRUCT paint{};
      HDC dc = ::BeginPaint(hwnd, &paint);
      RECT strip = paint.rcPaint;
      strip.bottom = (std::min)(strip.bottom, static_cast<LONG>(border));
      if (strip.top < strip.bottom) {
        ::FillRect(dc, &strip,
                   static_cast<HBRUSH>(::GetStockObject(BLACK_BRUSH)));
      }
      ::EndPaint(hwnd, &paint);
      return 0;
    }

    case WM_NCHITTEST: {
      const int border = TopBorderHeight(hwnd);
      if (border == 0) break;
      const LRESULT hit = ::DefWindowProcW(hwnd, message, wparam, lparam);
      const POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
      RECT window{};
      ::GetWindowRect(hwnd, &window);
      if (hit != HTCLIENT || point.y >= window.top + border) return hit;
      const LONG corner = -FrameInsets(hwnd, WS_OVERLAPPEDWINDOW, 0).left * 2;
      if (point.x < window.left + corner) return HTTOPLEFT;
      if (point.x >= window.right - corner) return HTTOPRIGHT;
      return HTTOP;
    }

    case WM_GETMINMAXINFO: {
      auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
      const UINT dpi = ::GetDpiForWindow(hwnd);
      const double scale = dpi > 0 ? dpi / 96.0 : 1.0;
      const DWORD style =
          static_cast<DWORD>(::GetWindowLongPtrW(hwnd, GWL_STYLE));
      const DWORD ex_style =
          static_cast<DWORD>(::GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
      const RECT frame = FrameInsets(hwnd, style, ex_style);
      const LONG nc_w = (-frame.left) + frame.right;
      const LONG nc_h =
          frame.bottom + (IsWindows11() ? 1 : TopBorderHeight(hwnd));
      info->ptMinTrackSize.x = ScaleRounded(860, scale) + nc_w;
      info->ptMinTrackSize.y = ScaleRounded(600, scale) + nc_h;
      return 0;
    }

    case WM_WINDOWPOSCHANGED: {
      const auto* pos = reinterpret_cast<const WINDOWPOS*>(lparam);
      if (pos && (pos->flags & SWP_FRAMECHANGED) != 0) {
        PlaceChildContent();
      }
      break;
    }

    case WM_DESTROY:
      window_handle_ = nullptr;
      Destroy();
      if (quit_on_close_) PostQuitMessage(0);
      return 0;

    case WM_DPICHANGED: {
      auto newRectSize = reinterpret_cast<RECT*>(lparam);
      LONG newWidth = newRectSize->right - newRectSize->left;
      LONG newHeight = newRectSize->bottom - newRectSize->top;
      SetWindowPos(hwnd, nullptr, newRectSize->left, newRectSize->top, newWidth,
                   newHeight, SWP_NOZORDER | SWP_NOACTIVATE);
      if (!IsWindows11()) ApplyFrameStyle(hwnd, rounded_corners_);
      PlaceChildContent();
      return 0;
    }

    case WM_SIZE: {
      if (wparam == SIZE_MINIMIZED) return 0;
      PlaceChildContent();
      return 0;
    }

    case WM_ACTIVATE:
      if (child_content_ != nullptr) SetFocus(child_content_);
      return 0;

    case WM_DWMCOLORIZATIONCOLORCHANGED:
      UpdateTheme(hwnd);
      return 0;
  }

  return DefWindowProc(window_handle_, message, wparam, lparam);
}

void Win32Window::Destroy() {
  OnDestroy();
  if (window_handle_) {
    DestroyWindow(window_handle_);
    window_handle_ = nullptr;
  }
  if (g_active_window_count == 0) {
    WindowClassRegistrar::GetInstance()->UnregisterWindowClass();
  }
}

Win32Window* Win32Window::GetThisFromHandle(HWND const window) noexcept {
  return reinterpret_cast<Win32Window*>(
      GetWindowLongPtr(window, GWLP_USERDATA));
}

void Win32Window::SetChildContent(HWND content) {
  child_content_ = content;
  SetParent(content, window_handle_);
  PlaceChildContent();
  SetFocus(child_content_);
}

RECT Win32Window::GetClientArea() {
  RECT frame{};
  GetClientRect(window_handle_, &frame);
  return frame;
}

HWND Win32Window::GetHandle() { return window_handle_; }

void Win32Window::SetQuitOnClose(bool quit_on_close) {
  quit_on_close_ = quit_on_close;
}

bool Win32Window::OnCreate() { return true; }
void Win32Window::OnDestroy() {}

void Win32Window::UpdateTheme(HWND const window) {
  if (has_explicit_theme_) return;
  DWORD light_mode = 1;
  DWORD light_mode_size = sizeof(light_mode);
  LSTATUS result = RegGetValue(HKEY_CURRENT_USER, kGetPreferredBrightnessRegKey,
                               kGetPreferredBrightnessRegValue,
                               RRF_RT_REG_DWORD, nullptr, &light_mode,
                               &light_mode_size);
  if (result == ERROR_SUCCESS) {
    dark_mode_ = light_mode == 0;
    bg_color_ = dark_mode_ ? RGB(16, 20, 24) : RGB(246, 248, 250);
    HBRUSH next_brush = ::CreateSolidBrush(bg_color_);
    if (next_brush) {
      if (bg_brush_) ::DeleteObject(bg_brush_);
      bg_brush_ = next_brush;
    }
    const DWORD build = GetWindowsBuildNumber();
    if (build >= 17763) {
      const DWORD attr = build >= 18985
                             ? DWMWA_USE_IMMERSIVE_DARK_MODE
                             : DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1;
      BOOL enable_dark_mode = dark_mode_ ? TRUE : FALSE;
      DwmSetWindowAttribute(window, attr, &enable_dark_mode,
                            sizeof(enable_dark_mode));
    }
  }
}
