cmake_minimum_required(VERSION 3.24)
project(QiTideNativeStudio VERSION 2.0.0 LANGUAGES CXX)

if(NOT WIN32)
  message(FATAL_ERROR "QiTideNativeStudio D3D11 + WebView2 native target requires Windows x64.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
  add_compile_options(/utf-8 /W3 /MP /EHsc)
endif()

include(FetchContent)

# ---------------------------------------------------------------------------
# 1. Open Dependencies (WebView2 NuGet + nlohmann/json header-only)
#    Zero proprietary Cubism SDK or closed-source binaries.
# ---------------------------------------------------------------------------
FetchContent_Declare(
  webview2_sdk
  URL
    https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/1.0.2903.40/microsoft.web.webview2.1.0.2903.40.nupkg
    https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/1.0.2903.40
  URL_HASH SHA256=ef128016dd1e51c59178c827ed5b8aa3322c57afa8675d930f8109505542ad74
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(webview2_sdk)

FetchContent_Declare(
  nlohmann_json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/include.zip
  URL_HASH SHA256=a22461d13119ac5c78f205d3df1db13403e58ce1bb1794edc9313677313f4a9d
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(nlohmann_json)

# ---------------------------------------------------------------------------
# 2. QiTideNativeStudio — Pure C++20 LangRig v1 + Direct3D 11 + WebView2
# ---------------------------------------------------------------------------
add_executable(QiTideNativeStudio WIN32
  src/main.cpp
  src/langrig_math.cpp
  src/langrig_physics.cpp
  src/langrig_loader.cpp
  src/langrig_engine.cpp
  src/d3d11_texture_loader.cpp
  src/psd_reader.cpp
  src/vts_udp_tracker.cpp
  src/webview_overlay.cpp
)

set_target_properties(QiTideNativeStudio PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin"
  RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_BINARY_DIR}/bin"
  RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_CURRENT_BINARY_DIR}/bin"
)

target_include_directories(QiTideNativeStudio PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${webview2_sdk_SOURCE_DIR}/build/native/include"
  "${nlohmann_json_SOURCE_DIR}/include"
)

target_compile_definitions(QiTideNativeStudio PRIVATE
  UNICODE
  _UNICODE
  NOMINMAX
  WIN32_LEAN_AND_MEAN
  _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING
)

target_link_libraries(QiTideNativeStudio PRIVATE
  "${webview2_sdk_SOURCE_DIR}/build/native/x64/WebView2LoaderStatic.lib"
  d3d11
  dxgi
  d3dcompiler
  dcomp
  windowscodecs
  dwmapi
  ws2_32
  iphlpapi
  shlwapi
  ole32
  oleaut32
  uuid
  shell32
  user32
  gdi32
  advapi32
  version
)
