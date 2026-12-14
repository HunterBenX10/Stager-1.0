cmake_minimum_required(VERSION 3.16)
project(Stager LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(IMGUI third_party/imgui)
add_executable(Stager WIN32
  src/app/AppState.cpp
  src/app/Camera.cpp
  src/app/Channels.cpp
  src/app/Picking.cpp
  src/app/Platform.cpp
  src/app/Pose.cpp
  src/app/Presets.cpp
  src/app/RenderJob.cpp
  src/app/SceneObjects.cpp
  src/app/Studio.cpp
  src/app/UndoState.cpp
  src/app/Util.cpp
  src/io/FbxAnimExport.cpp
  src/io/ControlRigExport.cpp
  src/io/Resources.cpp
  src/io/SceneFiles.cpp
  src/io/VideoWriter.cpp
  src/io/WebViewer.cpp
  src/io/stb_impl.cpp
  src/main.cpp
  src/render/Displace.cpp
  src/render/RayTrace.cpp
  src/render/Denoise.cpp
  src/render/ShaderCache.cpp
  src/io/ImageLoad.cpp
  src/render/Renderer.cpp
  src/scene/Physics.cpp
  src/scene/Scene.cpp
  src/ui/GraphEditor.cpp
  src/ui/LightsPanel.cpp
  src/ui/MainWindow.cpp
  src/ui/MarkingMenu.cpp
  src/ui/MaterialsPanel.cpp
  src/ui/Modeling.cpp
  src/ui/ModelingPanels.cpp
  src/ui/Outliner.cpp
  src/ui/PhysicsPanel.cpp
  src/ui/PhysicsTools.cpp
  src/ui/Preferences.cpp
  src/ui/RenderPanel.cpp
  src/ui/RigBuilder.cpp
  src/ui/Rigging.cpp
  src/ui/Curves.cpp
  src/ui/Annotate.cpp
  src/ui/Constraints.cpp
  src/ui/DrivenKeys.cpp
  src/io/FbxSkinExport.cpp
  src/io/MayaRigExport.cpp
  src/app/Inbetween.cpp
  src/app/AppLog.cpp
  src/app/ScriptEditor.cpp
  src/ui/SceneSetup.cpp
  src/ui/Sequencer.cpp
  src/ui/Timeline.cpp
  src/ui/ToolIcons.cpp
  src/ui/Toolbar.cpp
  src/ui/UVEditor.cpp
  src/ui/Viewport.cpp
  src/ui/ViewportTools.cpp
  src/ui/VisualsPanel.cpp
  src/ui/CameraPanel.cpp
  src/ui/Widgets.cpp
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
  src src/app src/ui src/io src/render src/scene ${IMGUI} ${IMGUI}/backends third_party/imguizmo third_party/ufbx third_party/stb)
target_compile_definitions(Stager PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
target_link_libraries(Stager PRIVATE d3d11 dxgi d3dcompiler dwmapi comdlg32 shell32 mfuuid ole32 uuid windowscodecs)

if(MSVC)
  target_compile_options(Stager PRIVATE /W3 /MP /utf-8)
  # Static runtime: the .exe runs without installing the VC++ redistributable.
  set_property(TARGET Stager PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT Stager)
else()
  target_link_options(Stager PRIVATE -municode -static)
endif()
