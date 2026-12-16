cmake_minimum_required(VERSION 3.24)
project(sherlock_awakened_vr LANGUAGES CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "O jogo e 32-bit: configure com -A Win32")
endif()

# CRT estatico: o jogo traz o proprio msvcr71.dll (docs/00-descoberta.md, 0.3).
set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_API_LAYERS OFF CACHE BOOL "" FORCE)
set(BUILD_CONFORMANCE_TESTS OFF CACHE BOOL "" FORCE)
set(DYNAMIC_LOADER OFF CACHE BOOL "" FORCE)
FetchContent_Declare(openxr
  GIT_REPOSITORY https://github.com/KhronosGroup/OpenXR-SDK.git
  GIT_TAG release-1.1.65
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(openxr)
# O SDK forca CRT dinamico no loader estatico.
set_property(TARGET openxr_loader PROPERTY MSVC_RUNTIME_LIBRARY "${CMAKE_MSVC_RUNTIME_LIBRARY}")

FetchContent_Declare(minhook
  GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
  GIT_TAG v1.3.4
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(minhook)

add_subdirectory(src/shvr)
add_subdirectory(tools/xrprobe)
add_subdirectory(tools/headtest)
add_subdirectory(tools/iktest)
