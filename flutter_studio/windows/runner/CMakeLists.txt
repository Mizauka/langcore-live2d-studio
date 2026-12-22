cmake_minimum_required(VERSION 3.20)
project(runner LANGUAGES CXX)

# ---------------------------------------------------------------------------
# Pure C++20 LangRig v1 + Direct3D 11 + VTS UDP Core Static Library
# Reuses the exact single-source-of-truth native/src engine (zero Cubism SDK).
# ---------------------------------------------------------------------------
get_filename_component(LANGRIG_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(LANGRIG_NATIVE_SRC "${LANGRIG_REPO_ROOT}/native/src")

# Resolve nlohmann/json header-only library via FetchContent (cached inside Flutter build dir)
include(FetchContent)
FetchContent_Declare(
  nlohmann_json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/include.zip
  URL_HASH SHA256=a22461d13119ac5c78f205d3df1db13403e58ce1bb1794edc9313677313f4a9d
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(nlohmann_json)
set(LANGRIG_JSON_INCLUDE "${nlohmann_json_SOURCE_DIR}/include")

add_library(langrig_core STATIC
  "${LANGRIG_NATIVE_SRC}/langrig_math.cpp"
  "${LANGRIG_NATIVE_SRC}/langrig_simd.cpp"
  "${LANGRIG_NATIVE_SRC}/langrig_simd_avx2.cpp"
  "${LANGRIG_NATIVE_SRC}/langrig_skeleton.cpp"
  "${LANGRIG_NATIVE_SRC}/langrig_physics.cpp"
  "${LANGRIG_NATIVE_SRC}/langrig_zip.cpp"
  "${LANGRIG_NATIVE_SRC}/langrig_graph.cpp"
  "${LANGRIG_NATIVE_SRC}/langrig_loader.cpp"
  "${LANGRIG_NATIVE_SRC}/langrig_engine.cpp"
  "${LANGRIG_NATIVE_SRC}/langrig_moc3_runtime.cpp"
  "${LANGRIG_NATIVE_SRC}/moc3_native_parser.cpp"
  "${LANGRIG_NATIVE_SRC}/moc3_physics.cpp"
  "${LANGRIG_NATIVE_SRC}/moc3_motion.cpp"
  "${LANGRIG_NATIVE_SRC}/langrig_postfx.cpp"
  "${LANGRIG_NATIVE_SRC}/d3d11_texture_loader.cpp"
  "${LANGRIG_NATIVE_SRC}/psd_reader.cpp"
  "${LANGRIG_NATIVE_SRC}/vts_udp_tracker.cpp"
  "${LANGRIG_REPO_ROOT}/native/rhi/d3d11/rhi_d3d11.cpp"
  "spout_sender.cpp"
  "obs_output_window.cpp"
  "stage_swapchain_window.cpp"
  "langrig_flutter_bridge.cpp"
)

if(MSVC)
  set_source_files_properties("${LANGRIG_NATIVE_SRC}/langrig_simd_avx2.cpp" PROPERTIES
    COMPILE_OPTIONS "/arch:AVX2"
  )
endif()

target_compile_features(langrig_core PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(langrig_core PRIVATE
    /utf-8 /W3 /EHsc
    $<$<NOT:$<CONFIG:Debug>>:/O2 /Ob3 /Oi /Ot /fp:fast /GL>
  )
endif()

target_include_directories(langrig_core PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${LANGRIG_NATIVE_SRC}"
  "${LANGRIG_REPO_ROOT}/native"
  "${LANGRIG_JSON_INCLUDE}"
)

target_compile_definitions(langrig_core PRIVATE
  UNICODE
  _UNICODE
  NOMINMAX
  WIN32_LEAN_AND_MEAN
  _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING
)

target_link_libraries(langrig_core PRIVATE
  flutter
  flutter_wrapper_app
  flutter_wrapper_plugin
  d3d11
  dxgi
  dcomp
  d3dcompiler
  windowscodecs
  ws2_32
  iphlpapi
  shlwapi
  ole32
  oleaut32
  uuid
  shell32
  winmm
)

# ---------------------------------------------------------------------------
# Flutter Windows Runner Executable
# ---------------------------------------------------------------------------
add_executable(${BINARY_NAME} WIN32
  "flutter_window.cpp"
  "main.cpp"
  "utils.cpp"
  "win32_window.cpp"
  "${FLUTTER_MANAGED_DIR}/generated_plugin_registrant.cc"
  "Runner.rc"
  "runner.exe.manifest"
)

apply_standard_settings(${BINARY_NAME})
if(MSVC)
  target_compile_options(${BINARY_NAME} PRIVATE /utf-8)
  target_link_options(${BINARY_NAME} PRIVATE $<$<NOT:$<CONFIG:Debug>>:/LTCG>)
endif()

target_compile_definitions(${BINARY_NAME} PRIVATE "FLUTTER_VERSION=\"${FLUTTER_VERSION}\"")
target_compile_definitions(${BINARY_NAME} PRIVATE "FLUTTER_VERSION_MAJOR=${FLUTTER_VERSION_MAJOR}")
target_compile_definitions(${BINARY_NAME} PRIVATE "FLUTTER_VERSION_MINOR=${FLUTTER_VERSION_MINOR}")
target_compile_definitions(${BINARY_NAME} PRIVATE "FLUTTER_VERSION_PATCH=${FLUTTER_VERSION_PATCH}")
target_compile_definitions(${BINARY_NAME} PRIVATE "FLUTTER_VERSION_BUILD=${FLUTTER_VERSION_BUILD}")
target_compile_definitions(${BINARY_NAME} PRIVATE "NOMINMAX")

target_link_libraries(${BINARY_NAME} PRIVATE
  flutter
  flutter_wrapper_app
  flutter_wrapper_plugin
  langrig_core
  "dwmapi.lib"
  "winmm.lib"
)
target_include_directories(${BINARY_NAME} PRIVATE "${CMAKE_SOURCE_DIR}")

add_dependencies(${BINARY_NAME} flutter_assemble)

# ---------------------------------------------------------------------------
# Standalone .moc3 -> RGBA/Probe Extractor Tool (Zero-DLL Native Parser + Optional CubismCore)
# Default backend parses & evaluates .moc3 v1..v6 purely in C++20 with ZERO DLLs.
# Optionally loads Live2DCubismCore.dll at runtime when --backend cubism-core is passed.
# ---------------------------------------------------------------------------
add_executable(moc3_extractor
  "${LANGRIG_REPO_ROOT}/native/tools/moc3_extractor.cpp"
  "${LANGRIG_NATIVE_SRC}/moc3_native_parser.cpp"
)
target_compile_features(moc3_extractor PRIVATE cxx_std_20)
if(MSVC)
  target_compile_options(moc3_extractor PRIVATE
    /utf-8 /W3 /EHsc
    $<$<NOT:$<CONFIG:Debug>>:/O2 /Oi /Ot>
  )
endif()
target_include_directories(moc3_extractor PRIVATE "${LANGRIG_JSON_INCLUDE}" "${LANGRIG_NATIVE_SRC}")
target_compile_definitions(moc3_extractor PRIVATE
  UNICODE
  _UNICODE
  NOMINMAX
  WIN32_LEAN_AND_MEAN
  _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING
)
target_link_libraries(moc3_extractor PRIVATE
  windowscodecs
  ole32
)
add_dependencies(${BINARY_NAME} moc3_extractor)

# ---------------------------------------------------------------------------
# Phase 2 RHI Hardware Selftest (Cross-Device DXGI Shared NT Handle + Shaders)
# ---------------------------------------------------------------------------
add_executable(rhi_selftest
  "${LANGRIG_REPO_ROOT}/native/tools/rhi_selftest.cpp"
  "${LANGRIG_REPO_ROOT}/native/rhi/d3d11/rhi_d3d11.cpp"
)
target_compile_features(rhi_selftest PRIVATE cxx_std_20)
if(MSVC)
  target_compile_options(rhi_selftest PRIVATE /utf-8 /W3 /EHsc)
endif()
target_include_directories(rhi_selftest PRIVATE "${LANGRIG_REPO_ROOT}/native")
target_compile_definitions(rhi_selftest PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(rhi_selftest PRIVATE d3d11 dxgi d3dcompiler)
add_dependencies(${BINARY_NAME} rhi_selftest)
