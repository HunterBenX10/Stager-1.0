#pragma once
// Everything the app's modules share: the libraries, then each module's types, globals and functions.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commdlg.h>
#include <d3d11.h>
#include <dxgi1_6.h>

#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "stb_image.h"
#include "stb_image_write.h"
#include "IconIds.h"
#include "Resources.h"

#include "ImGuizmo.h"
#include "Physics.h"
#include "Renderer.h"
#include "Scene.h"
#include "Keys.h"
#include "Model.h"
#include <functional>
#include <ctime>
#include "VideoWriter.h"
#include "Primitives.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <functional>
#include <map>
#include <array>
#include <unordered_map>
#include <unordered_set>
#include <set>
#include <type_traits>
#include <string>
#include <vector>

inline const char* kVersion = "1.1";

#include "app/Platform.h"
#include "app/Util.h"
#include "app/AppState.h"
#include "app/Camera.h"
#include "app/Pose.h"
#include "io/FbxAnimExport.h"
#include "io/ControlRigExport.h"
#include "app/AppLog.h"
#include "app/Picking.h"
#include "app/Channels.h"
#include "app/Presets.h"
#include "app/UndoState.h"
#include "app/RenderJob.h"
#include "ui/Widgets.h"
#include "ui/Viewport.h"
#include "app/SceneObjects.h"
#include "io/SceneFiles.h"
#include "io/WebViewer.h"
#include "app/Studio.h"
#include "ui/SceneSetup.h"
#include "ui/ViewportTools.h"
#include "ui/ToolIcons.h"
#include "ui/Modeling.h"
#include "ui/ModelingPanels.h"
#include "ui/UVEditor.h"
#include "ui/MarkingMenu.h"
#include "ui/MaterialsPanel.h"
#include "ui/Outliner.h"
#include "ui/LightsPanel.h"
#include "ui/VisualsPanel.h"
#include "ui/Preferences.h"
#include "ui/Toolbar.h"
#include "ui/Timeline.h"
#include "ui/GraphEditor.h"
#include "ui/RenderPanel.h"
#include "ui/Sequencer.h"
#include "ui/PhysicsPanel.h"
#include "ui/Rigging.h"
#include "ui/RigBuilder.h"
#include "ui/PhysicsTools.h"
#include "ui/MainWindow.h"
