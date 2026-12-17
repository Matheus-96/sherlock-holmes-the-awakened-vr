add_library(shvr SHARED shvr.cpp xr.cpp head.cpp probe.cpp inputprobe.cpp controls.cpp body.cpp hud.cpp)
set_target_properties(shvr PROPERTIES PREFIX "" SUFFIX ".asi")
target_compile_definitions(shvr PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS
  XR_USE_PLATFORM_WIN32 XR_USE_GRAPHICS_API_D3D12)
target_link_libraries(shvr PRIVATE minhook OpenXR::openxr_loader d3d9 d3d12 dxgi advapi32)
