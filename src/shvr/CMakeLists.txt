add_library(shvr SHARED shvr.cpp)
set_target_properties(shvr PROPERTIES PREFIX "" SUFFIX ".asi")
target_compile_definitions(shvr PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
target_link_libraries(shvr PRIVATE minhook d3d9 advapi32)
