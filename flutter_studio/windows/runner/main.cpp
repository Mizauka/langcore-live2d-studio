#include <flutter/dart_project.h>
#include <flutter/flutter_view_controller.h>
#include <windows.h>

#include "flutter_window.h"
#include "utils.h"

int APIENTRY wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE prev,
                      _In_ wchar_t* command_line, _In_ int show_command) {
  if (!::AttachConsole(ATTACH_PARENT_PROCESS) && ::IsDebuggerPresent()) {
    CreateAndAttachConsole();
  }

  // Opt out of Windows 11 automatic background Power Throttling & Timer Resolution Degradation!
  // Without this, the instant QiTide Studio moves behind a fullscreen/borderless 3D game, Win11
  // silently degrades WaitableTimer from 0.5ms to 15.6-64ms and throttles background threads,
  // causing severe Live2D / Spout2 stuttering during game recording & streaming.
  {
    struct LocalProcPowerThrottling {
      ULONG Version;
      ULONG ControlMask;
      ULONG StateMask;
    };
    using SetProcInfoFn = BOOL(WINAPI*)(HANDLE, INT, LPVOID, DWORD);
    HMODULE hK32 = ::GetModuleHandleW(L"kernel32.dll");
    auto pSetProcInfo = hK32
        ? reinterpret_cast<SetProcInfoFn>(::GetProcAddress(hK32, "SetProcessInformation"))
        : nullptr;
    if (pSetProcInfo) {
      LocalProcPowerThrottling ppt = {};
      ppt.Version = 1;  // PROCESS_POWER_THROTTLING_CURRENT_VERSION
      // Disable BOTH EXECUTION_SPEED (0x1) and IGNORE_TIMER_RESOLUTION (0x4)
      ppt.ControlMask = 0x1u | 0x4u;
      ppt.StateMask = 0u;
      pSetProcInfo(::GetCurrentProcess(), 4 /* ProcessPowerThrottling */, &ppt, sizeof(ppt));
    }
  }

  ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  flutter::DartProject project(L"data");
  // Flutter 3.50 defaults to Impeller-on-GLES-on-ANGLE on Windows, which re-encodes the entire
  // Valance UI every frame at 60Hz (~15-19% of a CPU core). Skia honors RepaintBoundary caching
  // and dramatically lowers steady-state CPU & GPU compositor cost for live 60/120 FPS textures.
  project.set_impeller_switch(flutter::ImpellerSwitch::Disabled);
  std::vector<std::string> command_line_arguments = GetCommandLineArguments();
  project.set_dart_entrypoint_arguments(std::move(command_line_arguments));

  FlutterWindow window(project);
  Win32Window::Point origin(60, 40);
  Win32Window::Size size(1440, 900);
  if (!window.Create(L"QiTide LangRig Studio", origin, size)) {
    return EXIT_FAILURE;
  }
  window.SetQuitOnClose(true);

  ::MSG msg;
  while (::GetMessage(&msg, nullptr, 0, 0)) {
    ::TranslateMessage(&msg);
    ::DispatchMessage(&msg);
  }

  ::CoUninitialize();
  return EXIT_SUCCESS;
}
