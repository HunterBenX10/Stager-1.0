cmake_minimum_required(VERSION 3.16)
project(Stager LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(IMGUI third_party/imgui)
add_executable(Stager WIN32
  src/main.cpp
  src/Renderer.cpp
  src/Scene.cpp
  src/Physics.cpp
  src/VideoWriter.cpp
  src/RayTrace.cpp
  src/stb_impl.cpp
  src/app.rc
  ${IMGUI}/imgui.cpp
  ${IMGUI}/imgui_draw.cpp
  ${IMGUI}/imgui_tables.cpp
  ${IMGUI}/imgui_widgets.cpp
  ${IMGUI}/backends/imgui_impl_win32.cpp
  ${IMGUI}/backends/imgui_impl_dx11.cpp
  third_party/imguizmo/ImGuizmo.cpp
  third_party/ufbx/ufbx.c
)
target_include_directories(Stager PRIVATE
  src ${IMGUI} ${IMGUI}/backends third_party/imguizmo third_party/ufbx third_party/stb)
target_compile_definitions(Stager PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
target_link_libraries(Stager PRIVATE d3d11 dxgi d3dcompiler dwmapi comdlg32 shell32 mfuuid ole32 uuid)

if(MSVC)
  target_compile_options(Stager PRIVATE /W3 /MP /utf-8)
  # Static runtime: the .exe runs without installing the VC++ redistributable.
  set_property(TARGET Stager PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT Stager)
else()
  target_link_options(Stager PRIVATE -municode -static)
endif()
