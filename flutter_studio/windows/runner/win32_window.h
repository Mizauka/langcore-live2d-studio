#ifndef RUNNER_WIN32_WINDOW_H_
#define RUNNER_WIN32_WINDOW_H_

#include <windows.h>

#include <string>

class Win32Window {
 public:
  struct Point {
    int x;
    int y;
    Point(int x, int y) : x(x), y(y) {}
  };

  struct Size {
    unsigned int width;
    unsigned int height;
    Size(unsigned int width, unsigned int height)
        : width(width), height(height) {}
  };

  Win32Window();
  virtual ~Win32Window();

  bool Create(const std::wstring& title, const Point& origin, const Size& size);
  bool CreateWithPhysicalRect(const std::wstring& title, const RECT& bounds);
  bool Show();
  bool ShowWithCommand(int show_command);
  void Destroy();
  void SetChildContent(HWND content);
  HWND GetHandle();
  void SetQuitOnClose(bool quit_on_close);
  RECT GetClientArea();

  static DWORD GetWindowsBuildNumber();
  static bool IsWindows11();
  static bool IsMaximizedWindow(HWND hwnd);
  static bool IsMinimizedWindow(HWND hwnd);
  static RECT FrameInsets(HWND hwnd, DWORD style, DWORD ex_style);

  void SetWindowAppearance(bool dark_mode, COLORREF bg_color);

 protected:
  virtual LRESULT MessageHandler(HWND window,
                                 UINT const message,
                                 WPARAM const wparam,
                                 LPARAM const lparam) noexcept;
  virtual bool OnCreate();
  virtual void OnDestroy();

  void PlaceChildContent();
  void ApplyFrameStyle(HWND hwnd, bool rounded_corners);
  int TopBorderHeight(HWND hwnd) const;

 private:
  friend class WindowClassRegistrar;

  static LRESULT CALLBACK WndProc(HWND const window,
                                  UINT const message,
                                  WPARAM const wparam,
                                  LPARAM const lparam) noexcept;
  static Win32Window* GetThisFromHandle(HWND const window) noexcept;
  void UpdateTheme(HWND const window);

  bool quit_on_close_ = false;
  bool has_explicit_theme_ = false;
  bool dark_mode_ = false;
  bool rounded_corners_ = true;
  COLORREF bg_color_ = RGB(246, 248, 250);
  HBRUSH bg_brush_ = nullptr;
  HWND window_handle_ = nullptr;
  HWND child_content_ = nullptr;
};

#endif  // RUNNER_WIN32_WINDOW_H_
