cmake_minimum_required(VERSION 3.24)
project(QiTideNativeStudio VERSION 1.0.0 LANGUAGES CXX)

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
# 1. Third-Party Dependencies (WebView2 NuGet + nlohmann/json single-header)
# ---------------------------------------------------------------------------
FetchContent_Declare(
  webview2_sdk
  URL https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/1.0.2903.40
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
# 2. Live2D Cubism Core Discovery (Official Core SDK or Dynamic DLL Loader)
# ---------------------------------------------------------------------------
set(CUBISM_CORE_DIR "" CACHE PATH "Path to Live2D Cubism SDK for Native Core directory")

set(_CORE_CANDIDATES
  "${CUBISM_CORE_DIR}"
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/Core"
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/CubismSdkForNative/Core"
)

set(RESOLVED_CUBISM_CORE_DIR "")
foreach(_CAND IN LISTS _CORE_CANDIDATES)
  if(_CAND AND EXISTS "${_CAND}/include/Live2DCubismCore.h")
    set(RESOLVED_CUBISM_CORE_DIR "${_CAND}")
    break()
  endif()
endforeach()

set(USE_OFFICIAL_CORE_LIB FALSE)
set(CUBISM_CORE_LIB_PATH "")
set(CUBISM_CORE_DLL_PATH "")

if(RESOLVED_CUBISM_CORE_DIR)
  set(_DLL_IMPORT_LIB "${RESOLVED_CUBISM_CORE_DIR}/dll/windows/x86_64/Live2DCubismCore.lib")
  set(_DLL_BIN "${RESOLVED_CUBISM_CORE_DIR}/dll/windows/x86_64/Live2DCubismCore.dll")
  set(_STATIC_143 "${RESOLVED_CUBISM_CORE_DIR}/lib/windows/x86_64/143/Live2DCubismCore_MD.lib")
  set(_STATIC_142 "${RESOLVED_CUBISM_CORE_DIR}/lib/windows/x86_64/142/Live2DCubismCore_MD.lib")

  if(EXISTS "${_DLL_IMPORT_LIB}" AND EXISTS "${_DLL_BIN}")
    set(USE_OFFICIAL_CORE_LIB TRUE)
    set(CUBISM_CORE_LIB_PATH "${_DLL_IMPORT_LIB}")
    set(CUBISM_CORE_DLL_PATH "${_DLL_BIN}")
    message(STATUS "[Cubism] Using official Core DLL + import lib from: ${RESOLVED_CUBISM_CORE_DIR}")
  elseif(EXISTS "${_STATIC_143}")
    set(USE_OFFICIAL_CORE_LIB TRUE)
    set(CUBISM_CORE_LIB_PATH "${_STATIC_143}")
    message(STATUS "[Cubism] Using official Core static MD lib (143) from: ${RESOLVED_CUBISM_CORE_DIR}")
  elseif(EXISTS "${_STATIC_142}")
    set(USE_OFFICIAL_CORE_LIB TRUE)
    set(CUBISM_CORE_LIB_PATH "${_STATIC_142}")
    message(STATUS "[Cubism] Using official Core static MD lib (142) from: ${RESOLVED_CUBISM_CORE_DIR}")
  endif()
endif()

if(USE_OFFICIAL_CORE_LIB)
  set(CUBISM_CORE_INCLUDE_DIR "${RESOLVED_CUBISM_CORE_DIR}/include")
else()
  set(CUBISM_CORE_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/core_loader")
  message(STATUS "[Cubism] Official Core .lib not yet placed in native/third_party/Core — building with runtime Live2DCubismCore.dll dynamic loader.")
endif()

# ---------------------------------------------------------------------------
# 3. Live2D CubismNativeFramework (Official Open-Source 5-r.5, D3D11 Renderer)
# ---------------------------------------------------------------------------
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/CubismSdkForNative/Framework/CMakeLists.txt")
  set(CUBISM_FRAMEWORK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/CubismSdkForNative/Framework")
else()
  set(CUBISM_FRAMEWORK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/CubismNativeFramework")
endif()

set(FRAMEWORK_SOURCE "D3D11")
set(FRAMEWORK_DEFINITIOINS "CSM_TARGET_WIN_D3D11")
add_subdirectory("${CUBISM_FRAMEWORK_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/CubismFramework")
target_include_directories(Framework PUBLIC "${CUBISM_CORE_INCLUDE_DIR}")
target_compile_definitions(Framework PUBLIC CSM_TARGET_WIN_D3D11 NOMINMAX WIN32_LEAN_AND_MEAN)

# ---------------------------------------------------------------------------
# 4. QiTideNativeStudio Win32 + Direct3D 11 + WebView2 Executable
# ---------------------------------------------------------------------------
add_executable(QiTideNativeStudio WIN32
  src/main.cpp
  src/cubism_engine.cpp
  src/d3d11_texture_loader.cpp
  src/vts_udp_tracker.cpp
  src/webview_overlay.cpp
  src/core_loader/cubism_core_loader.cpp
)

set_target_properties(QiTideNativeStudio PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin"
  RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_BINARY_DIR}/bin"
  RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_CURRENT_BINARY_DIR}/bin"
)

target_include_directories(QiTideNativeStudio PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${CUBISM_CORE_INCLUDE_DIR}"
  "${webview2_sdk_SOURCE_DIR}/build/native/include"
  "${nlohmann_json_SOURCE_DIR}/include"
)

target_compile_definitions(QiTideNativeStudio PRIVATE
  UNICODE
  _UNICODE
  NOMINMAX
  WIN32_LEAN_AND_MEAN
  _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING
  CSM_TARGET_WIN_D3D11
)

if(USE_OFFICIAL_CORE_LIB)
  target_compile_definitions(QiTideNativeStudio PRIVATE QITIDE_HAS_OFFICIAL_CUBISM_CORE_LIB=1)
  target_link_libraries(QiTideNativeStudio PRIVATE "${CUBISM_CORE_LIB_PATH}")
endif()

target_link_libraries(QiTideNativeStudio PRIVATE
  Framework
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

# Copy official Cubism D3D11 HLSL shaders alongside executable
set(CUBISM_D3D11_SHADER_DIR "${CUBISM_FRAMEWORK_DIR}/src/Rendering/D3D11/Shaders")
add_custom_command(TARGET QiTideNativeStudio POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:QiTideNativeStudio>/FrameworkShaders"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CUBISM_D3D11_SHADER_DIR}/CubismEffect.fx"
    "$<TARGET_FILE_DIR:QiTideNativeStudio>/FrameworkShaders/CubismEffect.fx"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CUBISM_D3D11_SHADER_DIR}/CubismBlendMode.fx"
    "$<TARGET_FILE_DIR:QiTideNativeStudio>/FrameworkShaders/CubismBlendMode.fx"
  COMMENT "Copying Cubism D3D11 HLSL shaders into FrameworkShaders/"
)

if(CUBISM_CORE_DLL_PATH AND EXISTS "${CUBISM_CORE_DLL_PATH}")
  add_custom_command(TARGET QiTideNativeStudio POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CUBISM_CORE_DLL_PATH}"
      "$<TARGET_FILE_DIR:QiTideNativeStudio>/Live2DCubismCore.dll"
    COMMENT "Copying Live2DCubismCore.dll next to QiTideNativeStudio.exe"
  )
endif()
