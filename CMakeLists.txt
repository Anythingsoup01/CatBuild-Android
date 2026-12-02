# CatBuild-Android: CatEngine's Android build platform, a shared library the editor loads to build
# games for Android. Builds on Linux and Windows hosts.
#
# CatHub installs it with an engine (into <engine>/build/BuildPlatforms/<Name>), compiling it
# against that engine. By hand:
#   cmake -B build -DCATENGINE_SOURCE_DIR=<CatEngine>/CatEngine/src && cmake --build build
# and point the editor at it: CE_BUILD_PLATFORMS_PATH=<here>/build/BuildPlatforms.
cmake_minimum_required(VERSION 3.20)
project(CatBuildAndroid LANGUAGES CXX)

if(NOT DEFINED CATBUILD_OUTPUT_DIR)
  set(CATBUILD_OUTPUT_DIR "${CMAKE_BINARY_DIR}/BuildPlatforms")
endif()
# The engine's headers: only CatEngine/Build/BuildPlatformAPI.h and ShaderPack.h (standard
# library only) are used.
if(NOT EXISTS "${CATENGINE_SOURCE_DIR}/CatEngine/Build/BuildPlatformAPI.h")
  message(FATAL_ERROR "CatBuild-Android: set CATENGINE_SOURCE_DIR to CatEngine's CatEngine/src")
endif()

# shaderc compiles the game's GLSL to SPIR-V. Windows: the Vulkan SDK's shaderc_combined;
# Linux: the system's shaderc.
find_package(Vulkan QUIET COMPONENTS shaderc_combined)
if(TARGET Vulkan::shaderc_combined)
  set(CATBUILD_SHADERC Vulkan::shaderc_combined)
else()
  find_path(SHADERC_INCLUDE_DIR shaderc/shaderc.hpp)
  find_library(SHADERC_LIBRARY NAMES shaderc_shared shaderc_combined shaderc)
  if(NOT SHADERC_INCLUDE_DIR OR NOT SHADERC_LIBRARY)
    message(FATAL_ERROR "CatBuild-Android needs shaderc (Linux: the shaderc package; Windows: the Vulkan SDK)")
  endif()
  add_library(CatBuildShaderc INTERFACE)
  target_include_directories(CatBuildShaderc INTERFACE "${SHADERC_INCLUDE_DIR}")
  target_link_libraries(CatBuildShaderc INTERFACE "${SHADERC_LIBRARY}")
  set(CATBUILD_SHADERC CatBuildShaderc)
endif()

add_library(CatBuildAndroid SHARED
  src/CatBuildAndroid/AndroidPlatform.cpp
  src/CatBuildAndroid/AndroidTools.cpp
  src/CatBuildAndroid/ShaderCompiler.cpp
  src/CatBuildAndroid/Files.cpp
)
set_target_properties(CatBuildAndroid PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
  CXX_VISIBILITY_PRESET hidden # (only its two entry points)
  VISIBILITY_INLINES_HIDDEN ON
  PREFIX ""
  OUTPUT_NAME Android
  LIBRARY_OUTPUT_DIRECTORY "${CATBUILD_OUTPUT_DIR}"
  RUNTIME_OUTPUT_DIRECTORY "${CATBUILD_OUTPUT_DIR}") # (a .dll on Windows)
target_include_directories(CatBuildAndroid PRIVATE src "${CATENGINE_SOURCE_DIR}")
target_link_libraries(CatBuildAndroid PRIVATE ${CATBUILD_SHADERC})
if(MSVC)
  target_compile_options(CatBuildAndroid PRIVATE /utf-8 /W4)
else()
  target_compile_options(CatBuildAndroid PRIVATE -Wall -Wextra)
endif()

# The manifest the engine finds it by.
file(GENERATE OUTPUT "${CATBUILD_OUTPUT_DIR}/Android.catbuild" CONTENT
"Name=Android
DisplayName=Android
Description=A signed APK for Android phones and tablets or Meta Quest: the engine, the game's assets, its shaders compiled into the engine
Library=$<TARGET_FILE_NAME:CatBuildAndroid>
")

if(NOT TARGET CatBuildPlatforms)
  add_custom_target(CatBuildPlatforms) # builds every build platform
endif()
add_dependencies(CatBuildPlatforms CatBuildAndroid)
