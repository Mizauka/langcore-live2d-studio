#pragma once

#include <string>

namespace qitide {

struct CubismCoreStatus {
  bool loaded = false;
  bool staticLinked = false;
  uint32_t version = 0;
  std::string dllPath;
  std::string message;
};

class CubismCoreLoader {
 public:
  /**
   * Attempts to initialize Live2DCubismCore (immediately true when statically linked against
   * official `Live2DCubismCore_MD.lib`, or loads `Live2DCubismCore.dll` from standard locations).
   */
  static const CubismCoreStatus& EnsureLoaded(const std::wstring& exeDir = L"");
  static const CubismCoreStatus& GetStatus();
};

}  // namespace qitide
