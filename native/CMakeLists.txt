cmake_minimum_required(VERSION 3.20)
project(langrig_native LANGUAGES CXX)

if(APPLE)
  enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(LANGRIG_ENABLE_VULKAN "Enable Vulkan 1.2+ RHI backend when Vulkan SDK is available" ON)

include(FetchContent)
FetchContent_Declare(
  nlohmann_json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/include.zip
  URL_HASH SHA256=a22461d13119ac5c78f205d3df1db13403e58ce1bb1794edc9313677313f4a9d
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(nlohmann_json)
set(LANGRIG_JSON_INCLUDE "${nlohmann_json_SOURCE_DIR}/include")

set(LANGRIG_PORTABLE_SOURCES
  src/langrig_math.cpp
  src/langrig_simd.cpp
  src/langrig_skeleton.cpp
  src/langrig_physics.cpp
  src/langrig_zip.cpp
  src/langrig_graph.cpp
  src/moc3_native_parser.cpp
  src/moc3_physics.cpp
  src/moc3_motion.cpp
  rhi/rhi_factory.cpp
  rhi/vulkan/rhi_vulkan.cpp
)

if(WIN32)
  list(APPEND LANGRIG_PORTABLE_SOURCES rhi/d3d11/rhi_d3d11.cpp)
elseif(APPLE)
  list(APPEND LANGRIG_PORTABLE_SOURCES rhi/metal/rhi_metal.mm)
  set_source_files_properties(rhi/metal/rhi_metal.mm PROPERTIES
    COMPILE_OPTIONS "-fobjc-arc"
  )
endif()

add_library(langrig_core_portable STATIC ${LANGRIG_PORTABLE_SOURCES})
target_compile_features(langrig_core_portable PUBLIC cxx_std_20)
target_include_directories(langrig_core_portable PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${LANGRIG_JSON_INCLUDE}"
)

if(MSVC)
  target_compile_options(langrig_core_portable PRIVATE /utf-8 /W3 /EHsc)
  target_compile_definitions(langrig_core_portable PRIVATE
    UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING
  )
else()
  target_compile_options(langrig_core_portable PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

if(WIN32)
  target_link_libraries(langrig_core_portable PUBLIC d3d11 dxgi)
elseif(APPLE)
  target_link_libraries(langrig_core_portable PUBLIC
    "-framework Metal"
    "-framework IOSurface"
    "-framework Foundation"
    "-framework CoreFoundation"
  )
endif()

if(LANGRIG_ENABLE_VULKAN)
  find_package(Vulkan QUIET)
  if(Vulkan_FOUND)
    message(STATUS "[LangRig RHI] Vulkan SDK found -> enabling Vulkan 1.2+ RHI backend")
    target_compile_definitions(langrig_core_portable PUBLIC LANGRIG_ENABLE_VULKAN=1)
    target_link_libraries(langrig_core_portable PUBLIC Vulkan::Vulkan)
  else()
    message(STATUS "[LangRig RHI] Vulkan SDK not found -> Vulkan backend compiled as runtime stub")
  endif()
endif()

add_executable(portable_core_selftest tools/portable_core_selftest.cpp)
target_link_libraries(portable_core_selftest PRIVATE langrig_core_portable)
if(MSVC)
  target_compile_options(portable_core_selftest PRIVATE /utf-8 /W3 /EHsc)
  target_compile_definitions(portable_core_selftest PRIVATE NOMINMAX _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING)
endif()
