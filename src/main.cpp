// main.cpp - Stager: window, UI, camera, timeline, physics, snapshots, playblast/render export.
//
// Frame loop:  messages -> UI (ImGui) -> evaluate animation -> render 3D into the
//              viewport texture -> draw UI on top -> Present.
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
#include "LogoData.h"
#include "IconData.h"

#include "ImGuizmo.h"
#include "Physics.h"
#include "Renderer.h"
#include "Scene.h"
#include "Keys.h"
#include "Model.h"
#include <functional>
#include <ctime>
#include "VideoWriter.h"
#include "WebViewerTemplate.h"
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

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static const char* kVersion = "0.29";

// Ask laptop drivers (NVIDIA Optimus / AMD switchable graphics) for the fast GPU.
extern "C" {
__declspec(dllexport) DWORD NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}

// ============================================================================
// D3D11 device / swap chain
// ============================================================================
static ID3D11Device* g_device = nullptr;
static ID3D11DeviceContext* g_context = nullptr;
static IDXGISwapChain* g_swapChain = nullptr;
static ID3D11RenderTargetView* g_backBufferRTV = nullptr;
static UINT g_resizeW = 0, g_resizeH = 0;
static bool g_occluded = false;
static std::string g_pendingLoad;   // set by drag & drop
static bool g_gotInput = true;

static void createBackBufferRTV() {
    ID3D11Texture2D* bb = nullptr;
    g_swapChain->GetBuffer(0, IID_PPV_ARGS(&bb));
    g_device->CreateRenderTargetView(bb, nullptr, &g_backBufferRTV);
    bb->Release();
}

static std::string toUtf8(const std::wstring& w);
static std::wstring toWide(const std::string& s);
static std::string exeDirectory();

// ---------------------------------------------------------------------------
// GPU choice + tiny settings file (viewer_settings.ini next to the exe)
// ---------------------------------------------------------------------------
struct GpuInfo { std::string name; size_t vramMB = 0; };
static std::vector<GpuInfo> g_gpus;          // hardware GPUs, fastest first
static std::string g_gpuChoice = "auto";     // "auto", "power", or a GPU name
static int g_bgPresetSaved = 5;   // Studio (backdrop) on a first run
static int savedBackground(int b) { return (b >= 0 && b <= 3) || b == 5 ? b : 0; }

static std::string settingsPath() { return exeDirectory() + "stager_settings.ini"; }
static std::map<std::string, std::string> g_prefKV;   // every key=value from stager_settings.ini
static std::vector<std::string> g_recent;
static int g_workspace = 0;                            // panel layout (top right)              // File > Open Recent (newest first)
struct App;
static App* g_app = nullptr;
static void writePrefs(FILE* f);                       // App preferences (defined after App)
static void loadSettingsFile() {
    FILE* f = _wfopen(toWide(settingsPath()).c_str(), L"rb");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        std::string l(line);
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
        size_t eq = l.find('=');
        if (eq == std::string::npos) continue;
        std::string key = l.substr(0, eq), value = l.substr(eq + 1);
        if (key == "gpu") g_gpuChoice = value;
        if (key == "background") g_bgPresetSaved = std::atoi(value.c_str());
        if (key == "recent" && g_recent.size() < 8) g_recent.push_back(value);
        g_prefKV[key] = value;
    }
    fclose(f);
}
static void saveSettingsFile(int bgPreset) {
    FILE* f = _wfopen(toWide(settingsPath()).c_str(), L"wb");
    if (!f) return;
    fprintf(f, "gpu=%s\nbackground=%d\n", g_gpuChoice.c_str(), bgPreset);
    for (const std::string& r : g_recent) fprintf(f, "recent=%s\n", r.c_str());
    writePrefs(f);
    fclose(f);
}

// Lists the GPUs (fastest first) and returns the one to use (caller releases), or null for the default.
static IDXGIAdapter1* pickAdapter() {
    IDXGIFactory1* f1 = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&f1))) return nullptr;
    IDXGIFactory6* f6 = nullptr;
    f1->QueryInterface(__uuidof(IDXGIFactory6), (void**)&f6);

    std::vector<IDXGIAdapter1*> list;
    auto enumerate = [&](DXGI_GPU_PREFERENCE pref, std::vector<IDXGIAdapter1*>& out) {
        for (UINT i = 0;; i++) {
            IDXGIAdapter1* a = nullptr;
            HRESULT hr = f6 ? f6->EnumAdapterByGpuPreference(i, pref, __uuidof(IDXGIAdapter1), (void**)&a)
                            : f1->EnumAdapters1(i, &a);
            if (hr == DXGI_ERROR_NOT_FOUND || !a) break;
            DXGI_ADAPTER_DESC1 d;
            a->GetDesc1(&d);
            if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) { a->Release(); continue; }
            out.push_back(a);
        }
    };
    enumerate(DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, list);
    if (!f6) { // older Windows: biggest VRAM first
        std::sort(list.begin(), list.end(), [](IDXGIAdapter1* a, IDXGIAdapter1* b) {
            DXGI_ADAPTER_DESC1 da, db; a->GetDesc1(&da); b->GetDesc1(&db);
            return da.DedicatedVideoMemory > db.DedicatedVideoMemory;
        });
    }
    g_gpus.clear();
    for (IDXGIAdapter1* a : list) {
        DXGI_ADAPTER_DESC1 d;
        a->GetDesc1(&d);
        g_gpus.push_back({ toUtf8(d.Description), (size_t)(d.DedicatedVideoMemory / (1024 * 1024)) });
    }

    IDXGIAdapter1* chosen = nullptr;
    if (g_gpuChoice == "power") {
        if (f6) {
            std::vector<IDXGIAdapter1*> low;
            enumerate(DXGI_GPU_PREFERENCE_MINIMUM_POWER, low);
            if (!low.empty()) { chosen = low[0]; chosen->AddRef(); }
            for (auto* a : low) a->Release();
        } else if (!list.empty()) { chosen = list.back(); chosen->AddRef(); }
    } else if (g_gpuChoice != "auto") {
        for (size_t i = 0; i < list.size(); i++)
            if (g_gpus[i].name == g_gpuChoice) { chosen = list[i]; chosen->AddRef(); break; }
    }
    if (!chosen && !list.empty()) { chosen = list[0]; chosen->AddRef(); } // auto = fastest
    for (auto* a : list) a->Release();
    if (f6) f6->Release();
    f1->Release();
    return chosen;
}

static bool g_tearing = false;    // the swap chain may present without waiting for vsync
static UINT g_swapFlags = 0;
static bool createDevice(HWND hwnd) {
    // Flip model (smoother frame pacing, lower latency on Windows 10/11), with tearing allowed
    // so "Unlimited" frame rate really is; falls back to the old blit model if that fails.
    {
        IDXGIFactory5* f5 = nullptr;
        if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory5), (void**)&f5)) && f5) {
            BOOL allow = FALSE;
            if (SUCCEEDED(f5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow, sizeof(allow))) && allow) g_tearing = true;
            f5->Release();
        }
    }
    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    g_swapFlags = g_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
    sd.Flags = g_swapFlags;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    D3D_FEATURE_LEVEL got;
    HRESULT hr = E_FAIL;
    if (IDXGIAdapter1* adapter = pickAdapter()) {
        hr = D3D11CreateDeviceAndSwapChain(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels, 2,
                                           D3D11_SDK_VERSION, &sd, &g_swapChain, &g_device, &got, &g_context);
        if (hr == E_INVALIDARG)
            hr = D3D11CreateDeviceAndSwapChain(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels + 1, 1,
                                               D3D11_SDK_VERSION, &sd, &g_swapChain, &g_device, &got, &g_context);
        adapter->Release();
    }
    if (FAILED(hr))
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
                                           D3D11_SDK_VERSION, &sd, &g_swapChain, &g_device, &got, &g_context);
    if (hr == E_INVALIDARG) // Windows 7 style runtime without 11_1
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels + 1, 1,
                                           D3D11_SDK_VERSION, &sd, &g_swapChain, &g_device, &got, &g_context);
    if (FAILED(hr)) // no usable GPU: fall back to the WARP software rasterizer (slow but works)
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels + 1, 1,
                                           D3D11_SDK_VERSION, &sd, &g_swapChain, &g_device, &got, &g_context);
    if (FAILED(hr)) {   // older Windows: the classic blit swap chain
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD; sd.Flags = 0; g_swapFlags = 0; g_tearing = false;
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels + 1, 1,
                                           D3D11_SDK_VERSION, &sd, &g_swapChain, &g_device, &got, &g_context);
        if (FAILED(hr))
            hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels + 1, 1,
                                               D3D11_SDK_VERSION, &sd, &g_swapChain, &g_device, &got, &g_context);
    }
    if (FAILED(hr)) return false;
    {   // queue at most one frame: less input lag, fewer hitches
        IDXGIDevice1* dd = nullptr;
        if (SUCCEEDED(g_device->QueryInterface(__uuidof(IDXGIDevice1), (void**)&dd)) && dd) { dd->SetMaximumFrameLatency(1); dd->Release(); }
    }
    createBackBufferRTV();
    return true;
}

static void destroyDevice() {
    if (g_backBufferRTV) { g_backBufferRTV->Release(); g_backBufferRTV = nullptr; }
    if (g_swapChain) { g_swapChain->Release(); g_swapChain = nullptr; }
    if (g_context) { g_context->Release(); g_context = nullptr; }
    if (g_device) { g_device->Release(); g_device = nullptr; }
}

// ============================================================================
// Small helpers
// ============================================================================
static std::string toUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
static std::wstring toWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}
static std::string exeDirectory() {
    wchar_t buf[MAX_PATH];
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring p(buf);
    return toUtf8(p.substr(0, p.find_last_of(L"\\/") + 1));
}
static std::string openFileDialog(HWND owner, const wchar_t* filter = L"3D files (*.fbx;*.obj)\0*.fbx;*.obj\0All files\0*.*\0") {
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return {};
    return toUtf8(file);
}
// Save As: returns the chosen path (with defExt added if the user typed none), or "".
static std::string saveFileDialog(HWND owner, const wchar_t* filter, const wchar_t* defExt, const std::string& suggested) {
    wchar_t file[MAX_PATH] = L"";
    std::wstring w = toWide(suggested);
    wcsncpy(file, w.c_str(), MAX_PATH - 1);
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = defExt;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) return {};
    return toUtf8(file);
}
// Windows' folder picker (Vista+ style). "" if cancelled.
static std::string pickFolderDialog(HWND owner, const std::string& start) {
    std::string out;
    HRESULT ci = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IFileOpenDialog* dlg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog, (void**)&dlg)) && dlg) {
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        IShellItem* folder = nullptr;
        if (!start.empty() && SUCCEEDED(SHCreateItemFromParsingName(toWide(start).c_str(), nullptr, IID_IShellItem, (void**)&folder)) && folder) { dlg->SetFolder(folder); folder->Release(); }
        if (SUCCEEDED(dlg->Show(owner))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item)) && item) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) { out = toUtf8(path); CoTaskMemFree(path); }
                item->Release();
            }
        }
        dlg->Release();
    }
    if (SUCCEEDED(ci)) CoUninitialize();
    return out;
}
static std::string openImageDialog(HWND owner) {
    return openFileDialog(owner, L"Images (*.png;*.jpg;*.jpeg;*.tga;*.bmp;*.psd)\0*.png;*.jpg;*.jpeg;*.tga;*.bmp;*.psd\0All files\0*.*\0");
}
static std::string stemName(const std::string& file) {
    size_t dot = file.find_last_of('.');
    std::string s = dot == std::string::npos ? file : file.substr(0, dot);
    for (char& c : s) if (c == ' ' || c == '\\' || c == '/' || c == ':') c = '_';
    return s.empty() ? std::string("shot") : s;
}
static Mat4 rotationY(float degrees) {
    float a = degrees * kPi / 180.0f, c = std::cos(a), s = std::sin(a);
    Mat4 r = Mat4::identity();
    r.m[0][0] = c; r.m[0][2] = s; r.m[2][0] = -s; r.m[2][2] = c;
    return r;
}
static Mat4 translation(const Vec3& t) {
    Mat4 r = Mat4::identity();
    r.m[0][3] = t.x; r.m[1][3] = t.y; r.m[2][3] = t.z;
    return r;
}

// ============================================================================
// App state
// ============================================================================
struct OrbitCamera {
    Vec3 target{ 0, 1, 0 };
    float yaw = 20, pitch = 10;     // degrees
    float distance = 5;
    float focalLength = 50;         // mm, 35mm full-frame
};

struct ExportJob {
    bool active = false;
    bool single = false;   // a still: written as exactly <name>.png (what the Save As picked)
    int index = 0, count = 0;
    int startFrame = 0;
    std::string folder, baseName;
    std::chrono::steady_clock::time_point started;
    bool writePng = true;
    std::unique_ptr<VideoWriter> video;   // MP4 output (Media Foundation), null = PNG only
    std::string videoPath;
    std::string lastOutput;
    int loops = 1;                                // the video plays the range this many times (walk cycles)
    std::vector<std::vector<uint8_t>> cache;      // the frames of the first pass, reused for the repeats
    bool useCache = false;
    int total() const { return count * std::max(1, loops); }
};

struct App {
    HWND hwnd = nullptr;
    Scene scene;
    Renderer renderer;
    RenderTarget viewportRT, exportRT;
    RenderSettings settings;
    OrbitCamera orbit;
    int activeCamera = -1;          // -1 = orbit camera, otherwise index into scene.cameras

    // timeline
    double time = 0;
    bool playing = false;
    bool loop = true;
    float speed = 1.0f;
    bool turntable = false;
    float turntableSpeed = 30.0f;   // degrees per second
    float turntableAngle = 0.0f;
    float poseAngle = 0.0f;
    std::vector<Mat4> prevNodeWorld;  // pose one frame earlier (motion smear)         // the turntable angle of the pose computed last
    Vec3 turntablePivot;

    std::vector<Mat4> nodeWorld;
    Vec3 boundsMin, boundsMax;
    // Lighting / shadows use a steady box: every pose of the clip so far (grows, never shrinks),
    // reset when the clip, the meshes or a character's placement change - so the shadow camera
    // and light handles don't jitter with the animation.
    Vec3 stageMin = Vec3(1e30f, 1e30f, 1e30f), stageMax = Vec3(-1e30f, -1e30f, -1e30f);
    uint64_t stageKey = 0;

    // viewport
    int viewportW = 1280, viewportH = 720;
    bool matchRenderAspect = false;
    bool powerSaver = true;
    bool gpuChanged = false;        // shows "restart to apply"

    // panels (closable, reopen from View > Panels)
    bool showScene = true, showLook = true, showMaterials = true, showExport = true, showTimeline = true;

    // export settings
    int exportW = 1920, exportH = 1080;
    int exportStart = 0, exportEnd = 0;
    bool exportHQ = false;
    int outputFormat = 0;           // 0 MP4 video, 1 PNG frames, 2 both
    bool exportTurntable = false;
    bool exportSeamless = true;
    bool smoothPlayback = false;    // blend between frames instead of stepping whole frames     // looping clip: leave out the last frame (it's the first pose again)
    char exportFolder[512] = "";
    char exportName[128] = "shot";
    bool exportAsk = true;          // Render asks where to save (Save As) - the Folder field is the starting place
    int videoQuality = 1;           // MP4 bitrate: 0 standard, 1 high, 2 maximum
    int exportLoops = 1;            // repeat the range in the video (a walk cycle x 4)
    ExportJob job;

    std::string message;            // shown in a popup
    bool resetLayout = false;

    // physics (spring joints + cloth)
    Physics physics;
    bool timeJumped = true;         // scrub / clip change: snap the simulation to the pose
    bool showPhysics = true;
    bool showSequencer = true;
    bool showGraph = true;             // Graph Editor (under the timeline by default)
    bool showModeling = false;         // Modeling Toolkit
    bool showUV = false;               // UV Editor
    bool showSceneSetup = false;       // Scene setup: what each object is, lights / cameras from the file
    bool showRigging = false;          // Rigging Toolkit
    CurveSet curves;                   // keyed attributes (camera, lights, objects)
    bool autoKey = false;              // changing a keyed value keys it at the current frame
    char springKeywordsEdit[256] = "";

    // objects: the whole character, each mesh, and snapshots
    Mat4 modelXform = Mat4::identity();
    // The heavy part of a snapshot is shared (never copied), so undo history stays tiny.
    struct SnapData {
        std::vector<Mat4> world;                    // posed node matrices (after physics)
        std::vector<std::vector<Vertex>> cloth;     // per mesh simulated vertices (empty = none)
    };
    struct Snapshot {
        std::string name;
        std::shared_ptr<const SnapData> data;
        Mat4 root = Mat4::identity();               // moved with the gizmo
        Vec3 center, bmin, bmax;                    // at capture time
        bool visible = true;
    };
    std::vector<Snapshot> snapshots;
    // Collision objects you add (Add > Collider). Cloth and hair bump into them live.
    struct Collider {
        std::string name;
        int shape = 0;                  // 0 sphere, 1 capsule
        Mat4 xform = Mat4::identity();  // position / rotation / scale (gizmo)
        float radius = 0.25f;
        float halfLength = 0.3f;        // capsule: half the distance between the two end centres
        int linkedMesh = -1;            // >= 0: follows that mesh (e.g. the demo ball)
        Vec3 localCenter;               // centre in the linked mesh's space
        bool enabled = true;
    };
    std::vector<Collider> colliders;
    // Saved camera views (Add > Camera from view). "Look through" jumps the orbit camera there.
    struct UserCamera { std::string name; OrbitCamera orbit; };
    std::vector<UserCamera> userCameras;
    // Shot cameras: the viewport looks through the perspective camera (perspOrbit, the "cam" channels) or a
    // saved camera (userCameras[viewCam], its own keyable "ucam:i" channels). app.orbit is the working copy.
    OrbitCamera perspOrbit;
    int viewCam = -1;
    // Camera cuts (Unreal's Camera Cuts track): from `frame` on, look through `cam` (-1 perspective,
    // 0.. saved cameras, 1000 + k the file's cameras)
    struct Cut { int frame = 0; int cam = -1; };
    std::vector<Cut> cuts;
    bool useCuts = true;
    bool grabbing = false;          // Ctrl+drag on cloth / hair

    enum SelKind { SelNone, SelCharacter, SelMesh, SelSnapshot, SelCollider, SelLight, SelStudioLight, SelCamera, SelClip, SelGroup, SelExtra };
    // Outliner groups (folders): items of one kind, moved and edited together.
    enum GroupKind { GroupMeshes, GroupLights, GroupColliders, GroupSnapshots, GroupCameras };
    struct Group { std::string name; int kind = GroupMeshes; std::vector<int> members; bool open = true; };
    std::vector<Group> groups;
    Mat4 groupXform = Mat4::identity();   // gizmo proxy for the selected group
    std::vector<int> multi;               // Ctrl+click selection (same kind) for grouping
    int multiKind = -1;
    SelKind selKind = SelNone;
    int selIndex = -1;
    int gizmoOp = 0;                // 0 move, 1 rotate, 2 scale, 3 select only (no gizmo)
    bool gizmoLocal = false;
    float gizmoSize = 0.11f;        // ImGuizmo size in clip space (+ / - keys)
    bool pivotMode = false;         // edit the pivot instead of the object (toggle, or hold D)
    bool snapGrid = false;          // hold X
    bool snapVertex = false;        // hold V
    float snapStep = 0.1f;          // grid snap (m), rotation snaps to 15 degrees
    Mat4 lightXform = Mat4::identity();   // gizmo proxy for the selected light
    int selMaterial = -1;           // material being edited in the Materials panel
    std::vector<RenderTarget> thumbs;     // material balls
    std::vector<uint64_t> thumbKeys;
    std::string envPath;            // HDRI file
    bool showVisuals = true;
    bool rtWarned = false;          // the ray tracing warning was shown
    bool jointsInRenders = false;

    // turnaround sheet
    int turnViews = 4;              // 3, 4, 5 or 8 views
    bool turnOrtho = true;
    float turnTileAspect = 0.55f;   // tile width / height

    // Undo / redo: tiny byte snapshots of the editable state (see "Undo" below).
    // A mesh's geometry (modeling, UV edits, painted colour sets): kept in an undo step of its own
    struct MeshGeo {
        std::vector<Vertex> vertices; std::vector<uint32_t> indices; std::vector<MeshPart> parts;
        std::vector<uint32_t> faceSizes, faceVerts, faceFirstTri, wireIndices, baseWireIndices, controlPoint;
        std::vector<std::string> colorSetNames; std::vector<float> colors;
        Vec3 localMin, localMax, pivot;
        int subdivApplied = 0;
        std::vector<Vertex> baseVertices; std::vector<uint32_t> baseIndices; std::vector<MeshPart> baseParts; std::vector<float> baseColors; std::vector<uint32_t> baseControlPoint;
    };
    struct UndoEntry {
        std::vector<uint8_t> blob; std::vector<std::shared_ptr<const SnapData>> refs;
        int geoMesh = -1; std::shared_ptr<MeshGeo> geo;   // >= 0: a geometry step (swapped in and out), the blob is unused; -3 a texture step; -2 dropped
        int texIndex = -1; std::shared_ptr<std::vector<uint8_t>> texPixels;
        std::string label;
    };
    std::vector<UndoEntry> undoStack, redoStack;
    UndoEntry undoCurrent;
    bool undoValid = false;
    // Unsaved changes: the editable state when the stage was last opened / saved (compared on close / New / Open)
    std::vector<uint8_t> savedBlob;
    bool cleanPending = true;       // capture it at the start of the next frame (after a load / save finished)
    bool geoDirty = false;          // modeling / texture paint since then (not in the state blob)
    std::string toast;              // short status message (undo / redo)
    double toastUntil = 0;

    // Navigation gizmo: animated snap to a view
    bool camAnim = false;
    // Camera shake (keyable "Shake" channel on the camera): handheld noise on the view, deterministic per frame
    float camShake = 0.0f;          // 0 none, 1 = full Amount
    float shakeAmount = 1.5f;       // degrees at Shake 1
    float shakeSpeed = 7.0f;        // wobbles per second
    float shakeRough = 0.5f;        // 0 smooth sway, 1 jittery
    float shakeRoll = 0.5f;         // how much it rolls (tilts the horizon), times Amount
    float shakeMove = 0.0f;         // cm of position jolt at Shake 1
    int shakeHitFrames = 12;        // a hit dies away over this many frames
    double shakeTime = 0;           // the time the pose was computed for (exports too)
    // Simulation cache: each frame's cloth / hair state, so playback replays instead of simulating.
    struct SimCache {
        uint64_t key = 0;
        std::map<int, Physics::State> frames;
        size_t bytes = 0;
        bool chain = false;   // the live simulation has run unbroken from a cached / first frame
        int loaded = -1;      // frame whose cached state is in the simulation right now
    } simCache;
    struct Bake { bool active = false; int frame = 0, first = 0, last = 0; double savedTime = 0; bool savedPlaying = false; } bake;
    float physicsMs = 0;          // smoothed time the simulation takes per frame
    bool orthoView = false;      // orthographic orbit camera
    int orthoAxis = -1;          // set by clicking the axis widget (0..5); orbiting goes back to perspective
    float animT = 0, animFromYaw = 0, animFromPitch = 0, animToYaw = 0, animToPitch = 0;

    bool showStartCard = true;
    std::string retargetReport;     // result of the last "Import animation"
    bool gizmoHot = false;          // mouse over / dragging the gizmo last frame

    // Edit > Preferences (saved in stager_settings.ini)
    float orbitSpeed = 1.0f, zoomSpeed = 1.0f;
    float rotSnap = 15.0f;          // degrees per step when snapping rotation
    bool snapAbsolute = false;
    bool showVerts = false, showEdges = false, showFaces = false;   // component display on the selected mesh
    bool showIcons = true;          // light / camera / collider icons in the viewport
    int playStart = -1, playEnd = -1;   // playback range in frames (-1 = the clip's own start / end)
    double flashTime = -10;
    struct Paint { bool active = false; int target = 0; int mesh = -1; float value = 1.0f, radius = 0.06f, strength = 0.5f; bool stroke = false, physicsWas = true, smearDirty = false;
                   int joint = 0; int op = 0; bool skinDirty = false; } paint;   // target 0 cloth, 1 smear mask, 2 skin weights (joint = bone slot; op 0 replace, 1 add, 2 scale, 3 smooth)         // when something was selected: its icon pops up in the viewport and fades      // grid snap lands on the world grid (else: moves in whole steps)
    float uiScale = 1.0f;           // interface size
    int cacheMB = 768;              // most memory the simulation cache may use
    bool showPrefs = false;
    int frameLimit = 0;             // 0 vsync (monitor rate), 1 unlimited
    std::string scenePath;          // the .stager file open now ("" = not saved yet)
};
static void writePrefs(FILE* f) {
    if (!g_app) return;
    const App& a = *g_app;
    fprintf(f, "snapAbsolute=%d\nworkspace=%d\nframeLimit=%d\nsmoothPlayback=%d\n", (int)a.snapAbsolute, g_workspace, a.frameLimit, (int)a.smoothPlayback);
    fprintf(f, "gizmoSize=%g\nsnapStep=%g\nrotSnap=%g\norbitSpeed=%g\nzoomSpeed=%g\nuiScale=%g\ncacheMB=%d\n",
            a.gizmoSize, a.snapStep, a.rotSnap, a.orbitSpeed, a.zoomSpeed, a.uiScale, a.cacheMB);
    fprintf(f, "grid=%d\ngridOpacity=%g\ngridReach=%g\njointSize=%g\njointsXRay=%d\npowerSaver=%d\nmsaa=%d\nbackfaceCulling=%d\n",
            (int)a.settings.grid, a.settings.gridOpacity, a.settings.gridReach, a.settings.jointSize, (int)a.settings.jointsXRay,
            (int)a.powerSaver, a.settings.msaa, (int)a.settings.backfaceCulling);
}
static void applyPrefs(App& a) {
    auto f = [](const char* k, float& v) { auto it = g_prefKV.find(k); if (it != g_prefKV.end()) v = (float)std::atof(it->second.c_str()); };
    auto i = [](const char* k, int& v) { auto it = g_prefKV.find(k); if (it != g_prefKV.end()) v = std::atoi(it->second.c_str()); };
    auto b = [](const char* k, bool& v) { auto it = g_prefKV.find(k); if (it != g_prefKV.end()) v = std::atoi(it->second.c_str()) != 0; };
    b("snapAbsolute", a.snapAbsolute); b("smoothPlayback", a.smoothPlayback);
    { int w = 0; i("workspace", w); g_workspace = std::clamp(w, 0, 6); }
    i("frameLimit", a.frameLimit);
    f("gizmoSize", a.gizmoSize); f("snapStep", a.snapStep); f("rotSnap", a.rotSnap); f("orbitSpeed", a.orbitSpeed);
    f("zoomSpeed", a.zoomSpeed); f("uiScale", a.uiScale); i("cacheMB", a.cacheMB);
    b("grid", a.settings.grid); f("gridOpacity", a.settings.gridOpacity); f("gridReach", a.settings.gridReach);
    f("jointSize", a.settings.jointSize); b("jointsXRay", a.settings.jointsXRay); b("powerSaver", a.powerSaver);
    i("msaa", a.settings.msaa); b("backfaceCulling", a.settings.backfaceCulling);
    a.gizmoSize = std::clamp(a.gizmoSize, 0.04f, 0.35f); a.uiScale = std::clamp(a.uiScale, 0.7f, 2.0f);
    a.orbitSpeed = std::clamp(a.orbitSpeed, 0.1f, 5.0f); a.zoomSpeed = std::clamp(a.zoomSpeed, 0.1f, 5.0f);
    a.cacheMB = std::clamp(a.cacheMB, 64, 16384);
    if (a.settings.msaa != 1 && a.settings.msaa != 2 && a.settings.msaa != 4 && a.settings.msaa != 8) a.settings.msaa = 4;
}
static ID3D11ShaderResourceView* g_logo = nullptr;   // the Stager logo for the menu bar / About
static bool g_showAbout = false;
static ImFont* g_fontBold = nullptr;
static bool g_icons = false;                         // Segoe MDL2 / Fluent icons available
static float g_pickDistance = 1e30f;                 // ray distance of the last pick() hit
static size_t g_pickIndex = 0;                       // first index of the triangle hit (finds the material slot)
static ID3D11ShaderResourceView* g_iconTex = nullptr; // toolbar / outliner icons (IconData.h)
static void cancelEyedropper();

// ============================================================================
// Camera
// ============================================================================
static float fovFromFocal(float mm) { return 2.0f * std::atan(24.0f / (2.0f * mm)); } // vertical, 36x24 back

// Smooth noise, -1..1: value noise with a cubic blend (same value for the same t every time)
static float shakeNoise(double t, int seed) {
    const double fl = std::floor(t);
    auto h = [&](long long i) { uint32_t x = (uint32_t)(i * 2654435761u) ^ (uint32_t)(seed * 40503u + 0x9e3779b9u); x ^= x >> 15; x *= 0x2c1b3c6du; x ^= x >> 12; x *= 0x297a2d39u; x ^= x >> 15; return (x & 0xFFFFFF) / 8388607.5f - 1.0f; };
    const float f = (float)(t - fl), u = f * f * (3 - 2 * f);
    return h((long long)fl) * (1 - u) + h((long long)fl + 1) * u;
}
static CameraView buildCameraBase(App& app, float aspect);
static CameraView buildCamera(App& app, float aspect) {
    CameraView cv = buildCameraBase(app, aspect);
    const float k = app.camShake;
    if (std::fabs(k) < 1e-4f || app.shakeAmount <= 0) return cv;
    const double t = app.shakeTime * app.shakeSpeed;
    auto n = [&](int ch) { return shakeNoise(t, ch) + app.shakeRough * 0.5f * shakeNoise(t * 2.7 + 13.1, ch + 7) + app.shakeRough * 0.25f * shakeNoise(t * 6.1 + 5.3, ch + 17); };
    const float d2r = kPi / 180.0f;
    const float ax = n(1) * app.shakeAmount * k * d2r, ay = n(2) * app.shakeAmount * k * d2r, az = n(3) * app.shakeAmount * app.shakeRoll * k * d2r;
    Mat4 rx = Mat4::identity(), ry = Mat4::identity(), rz = Mat4::identity();
    rx.m[1][1] = std::cos(ax); rx.m[1][2] = -std::sin(ax); rx.m[2][1] = std::sin(ax); rx.m[2][2] = std::cos(ax);
    ry.m[0][0] = std::cos(ay); ry.m[0][2] = std::sin(ay); ry.m[2][0] = -std::sin(ay); ry.m[2][2] = std::cos(ay);
    rz.m[0][0] = std::cos(az); rz.m[0][1] = -std::sin(az); rz.m[1][0] = std::sin(az); rz.m[1][1] = std::cos(az);
    Mat4 jolt = Mat4::identity();   // camera-space position jolt
    const float mv = app.shakeMove * 0.01f * k;
    jolt.m[0][3] = n(4) * mv; jolt.m[1][3] = n(5) * mv; jolt.m[2][3] = n(6) * mv * 0.5f;
    cv.view = jolt * rz * rx * ry * cv.view;   // turn the camera about itself (view space)
    return cv;
}
static CameraView buildCameraBase(App& app, float aspect) {
    CameraView cv;
    Vec3 c = (app.boundsMin + app.boundsMax) * 0.5f;
    float radius = std::max(1e-3f, length(app.boundsMax - app.boundsMin) * 0.5f);

    if (app.activeCamera >= 0 && app.activeCamera < (int)app.scene.cameras.size()) {
        const CameraInfo& ci = app.scene.cameras[app.activeCamera];
        const Mat4& w = app.nodeWorld[ci.node];
        // Remove any scale (unit conversion) from the camera transform.
        Vec3 right = normalize(Vec3(w.m[0][0], w.m[1][0], w.m[2][0]));
        Vec3 up = normalize(Vec3(w.m[0][1], w.m[1][1], w.m[2][1]));
        Vec3 back = normalize(Vec3(w.m[0][2], w.m[1][2], w.m[2][2]));
        Vec3 pos = w.translation();
        Mat4 v = Mat4::identity();
        v.m[0][0] = right.x; v.m[0][1] = right.y; v.m[0][2] = right.z; v.m[0][3] = -dot(right, pos);
        v.m[1][0] = up.x;    v.m[1][1] = up.y;    v.m[1][2] = up.z;    v.m[1][3] = -dot(up, pos);
        v.m[2][0] = back.x;  v.m[2][1] = back.y;  v.m[2][2] = back.z;  v.m[2][3] = -dot(back, pos);
        cv.view = v;
        cv.position = pos;
        cv.fovY = ci.fovYDegrees * kPi / 180.0f;
        cv.yawDegrees = std::atan2(back.x, back.z) * 180.0f / kPi;
        float dist = length(pos - c);
        float zn = std::max(radius * 0.002f, (dist - radius * 3.0f) * 0.5f);
        cv.proj = perspectiveRH(cv.fovY, aspect, std::max(zn, 1e-4f), dist + radius * 20.0f);
        return cv;
    }

    OrbitCamera& o = app.orbit;
    float yaw = o.yaw * kPi / 180.0f, pitch = o.pitch * kPi / 180.0f;
    Vec3 dir(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw));
    // Straight up / down: keep "up" on screen pointing along the view's yaw
    Vec3 up(0, 1, 0);
    if (std::fabs(o.pitch) > 89.5f) up = Vec3(std::sin(yaw), 0, std::cos(yaw)) * (o.pitch > 0 ? -1.0f : 1.0f);
    cv.fovY = fovFromFocal(o.focalLength);
    cv.yawDegrees = o.yaw;
    if (app.orthoView) {
        // Same framing as the perspective view at the target, from far enough back to see everything
        float h = 2.0f * o.distance * std::tan(cv.fovY * 0.5f);
        float back = radius * 4.0f + o.distance;
        cv.position = o.target + dir * back;
        cv.view = lookAtRH(cv.position, o.target, up);
        cv.ortho = true;
        cv.orthoHeight = h;
        cv.proj = orthoRH(h * aspect, h, std::max(back * 0.001f, 1e-4f), back + radius * 20.0f);
        return cv;
    }
    cv.position = o.target + dir * o.distance;
    cv.view = lookAtRH(cv.position, o.target, up);
    float zn = std::max(o.distance * 0.01f, 1e-4f);
    cv.proj = perspectiveRH(cv.fovY, aspect, zn, o.distance + radius * 20.0f);
    return cv;
}

static void frameCamera(App& app) {
    app.camAnim = false;
    Vec3 c = (app.boundsMin + app.boundsMax) * 0.5f;
    float radius = std::max(1e-3f, length(app.boundsMax - app.boundsMin) * 0.5f);
    app.orbit.target = c;
    float fov = fovFromFocal(app.orbit.focalLength);
    float aspect = (float)app.viewportW / std::max(1, app.viewportH);
    float halfFov = std::min(fov, 2.0f * std::atan(std::tan(fov * 0.5f) * aspect)) * 0.5f;
    app.orbit.distance = radius / std::sin(halfFov) * 1.05f;
    app.activeCamera = -1;
}
static bool g_graphHovered = false;   // the Graph Editor has F / A of its own
// Frame a box (F on a selection): same fit as framing the whole model
static void frameBox(App& app, Vec3 mn, Vec3 mx) {
    app.camAnim = false;
    const Vec3 c = (mn + mx) * 0.5f;
    const float radius = std::max(0.03f, length(mx - mn) * 0.5f);
    app.orbit.target = c;
    float fov = fovFromFocal(app.orbit.focalLength);
    float aspect = (float)app.viewportW / std::max(1, app.viewportH);
    float halfFov = std::min(fov, 2.0f * std::atan(std::tan(fov * 0.5f) * aspect)) * 0.5f;
    app.orbit.distance = radius / std::sin(halfFov) * 1.15f;
    app.activeCamera = -1;
}

// ============================================================================
// Animation / pose / physics
// ============================================================================
static Vec3 characterPivot(const App& app) { return app.modelXform.transformPoint(app.turntablePivot); }

// Animated pose + the character's own transform (+ turntable spin), before physics.
// Settings for drawing: with "lights follow model", the added lights turn with the character too
// Settings for drawing: lights set to follow the model (all of them, or each light's own switch)
// turn with the character
static RenderSettings lightsForModel(const App& app, const RenderSettings& in, float turntableDegrees) {
    RenderSettings s = in;
    s.modelYaw = 0;
    const bool all = s.lightsFollowModel;
    s.lightsFollowModel = false;   // handled here, light by light
    bool any = all || s.key.follow || s.fill.follow || s.rim.follow;
    for (int i = 0; i < s.lightCount; i++) any |= s.lights[i].follow;
    if (!any) return s;
    const Mat4& m = app.modelXform;
    float yaw = std::atan2(m.m[0][2], m.m[0][0]) * -180.0f / kPi + turntableDegrees;   // the character's turn about Y
    Vec3 piv = characterPivot(app);
    Mat4 r = translation(piv) * rotationY(yaw) * translation(piv * -1.0f);
    for (LightSettings* l : { &s.key, &s.fill, &s.rim })
        if (all || l->follow) l->yaw += yaw;
    for (int i = 0; i < s.lightCount; i++) {
        ExtraLight& l = s.lights[i];
        if (!all && !l.follow) continue;
        Vec3 p = r.transformPoint(Vec3(l.pos[0], l.pos[1], l.pos[2]));
        l.pos[0] = p.x; l.pos[1] = p.y; l.pos[2] = p.z;
        l.yaw += yaw;
    }
    return s;
}
// Glowing materials light their surroundings in real time: each emissive mesh becomes a point light
// at its current centre, sized like the mesh, coloured by its emission (and emissive map's average).
// Ray tracing lights from the surface itself, so it doesn't need these.
static void addGlowLights(App& app, RenderSettings& s) {
    if (s.rayTraced && s.mode == 0) return;
    static std::map<const void*, std::array<float, 3>> avgCache;   // emissive map average colour
    struct Glow { Vec3 pos; float col[3]; float power, size; };
    std::vector<Glow> glows;
    const Scene& sc = app.scene;
    for (const Mesh& m : sc.meshes) {
        if (m.deleted || !m.visible || m.vertices.empty()) continue;
        const Material* em = nullptr;
        for (const MeshPart& p : m.parts) {
            const Material& mt = sc.materials[p.material];
            if (mt.emitLight && mt.emissiveStrength > 0.01f && (!em || mt.emissiveStrength > em->emissiveStrength)) em = &mt;
        }
        if (!em) continue;
        float col[3] = { em->emissive[0], em->emissive[1], em->emissive[2] };
        int et = em->tex[TexEmissive];
        if (em->useTexture && et >= 0 && et < (int)sc.textures.size() && !sc.textures[et].rgba.empty()) {
            const TextureData& t = sc.textures[et];
            auto it = avgCache.find(t.rgba.data());
            if (it == avgCache.end()) {
                double a[3] = { 0, 0, 0 };
                size_t n = t.rgba.size() / 4, step = std::max<size_t>(1, n / 4096);
                size_t cnt = 0;
                for (size_t i = 0; i < n; i += step, cnt++) for (int c = 0; c < 3; c++) a[c] += t.rgba[i * 4 + c] / 255.0;
                it = avgCache.emplace(t.rgba.data(), std::array<float, 3>{ (float)(a[0] / cnt), (float)(a[1] / cnt), (float)(a[2] / cnt) }).first;
            }
            for (int c = 0; c < 3; c++) col[c] *= it->second[c];
        }
        const Vec3 lc = (m.localMin + m.localMax) * 0.5f;
        const float size = std::max(0.02f, length(m.localMax - m.localMin) * 0.5f);
        Vec3 p(0, 0, 0);
        if (m.skinned && !m.boneNodes.empty()) {
            for (size_t b = 0; b < m.boneNodes.size(); b++) p += (app.nodeWorld[m.boneNodes[b]] * m.geometryToBone[b]).transformPoint(lc);
            p = p * (1.0f / m.boneNodes.size());
        } else p = (m.instanceNodes.empty() ? Mat4::identity() : instanceWorld(app.nodeWorld, m, 0)).transformPoint(lc);
        p = m.userXform.transformPoint(p);
        float lum = col[0] * 0.3f + col[1] * 0.6f + col[2] * 0.1f;
        if (lum <= 0.001f) continue;
        glows.push_back({ p, { col[0], col[1], col[2] }, em->emissiveStrength * lum * size * size, size });
    }
    std::sort(glows.begin(), glows.end(), [](const Glow& a, const Glow& b) { return a.power > b.power; });
    for (const Glow& g : glows) {
        if (s.lightCount >= kMaxExtraLights) break;
        ExtraLight& l = s.lights[s.lightCount++];
        l = ExtraLight();
        snprintf(l.name, sizeof(l.name), "glow");
        l.type = LightOmni;
        l.pos[0] = g.pos.x; l.pos[1] = g.pos.y; l.pos[2] = g.pos.z;
        for (int c = 0; c < 3; c++) l.color[c] = g.col[c];
        // brightness of a glowing patch this size, seen from 1 m (emission x its area)
        l.intensity = g.power / std::max(1e-4f, g.col[0] * 0.3f + g.col[1] * 0.6f + g.col[2] * 0.1f) * 1.5f;
        l.radius = g.size;
        l.range = g.size * 25.0f + 1.5f;
    }
}
// ---- Sockets (Unreal): named attach points on joints, with an offset. A prop attached to a socket
// snaps its pivot there (weapon in the hand, sword on the back) and follows the joint.
struct Socket { char name[48] = "socket"; int node = -1; Mat4 offset = Mat4::identity(); float size = 0.08f; int pad = 0; };
static std::vector<Socket> g_sockets;
static int g_selSocket = -1;
// ---- Props attached to joints (keyed parent + offset)
static Mat4 orthoLerp(const Mat4& a, const Mat4& b, float t) {
    Mat4 m = lerp(a, b, t);
    // re-orthonormalise the rotation (keep each axis' length = its scale)
    Vec3 x(m.m[0][0], m.m[1][0], m.m[2][0]), y(m.m[0][1], m.m[1][1], m.m[2][1]);
    float sx = length(x), sy = length(y), sz = length(Vec3(m.m[0][2], m.m[1][2], m.m[2][2]));
    x = normalize(x); Vec3 z = normalize(cross(x, y)); y = cross(z, x);
    for (int r = 0; r < 3; r++) { m.m[r][0] = (&x.x)[r] * sx; m.m[r][1] = (&y.x)[r] * sy; m.m[r][2] = (&z.x)[r] * sz; }
    return m;
}
static int attachKeyIndex(const Mesh& m, double frame) {
    int k = 0;
    for (int i = 0; i < (int)m.attachKeys.size(); i++) if (m.attachKeys[i].frame <= frame + 1e-6) k = i;
    return k;
}
static Mat4 attachParent(const std::vector<Mat4>& W, int node) { return node >= 0 && node < (int)W.size() ? W[node] : Mat4::identity(); }
static Mat4 attachXform(const Mesh& m, const std::vector<Mat4>& W, double frame) {
    const int i = attachKeyIndex(m, frame);
    const Mesh::AttachKey& a = m.attachKeys[i];
    Mat4 off = a.offset;
    if (i + 1 < (int)m.attachKeys.size() && frame > a.frame) {
        const Mesh::AttachKey& b = m.attachKeys[i + 1];
        if (b.node == a.node && b.frame > a.frame) off = orthoLerp(a.offset, b.offset, (float)((frame - a.frame) / (b.frame - a.frame)));
    }
    return attachParent(W, a.node) * off;
}
static void sortAttachKeys(Mesh& m) {
    std::stable_sort(m.attachKeys.begin(), m.attachKeys.end(), [](const Mesh::AttachKey& a, const Mesh::AttachKey& b) { return a.frame < b.frame; });
}
// The key at this frame (made from what's active here if there isn't one)
static Mesh::AttachKey& attachKeyAt(Mesh& m, int frame) {
    for (Mesh::AttachKey& k : m.attachKeys) if (k.frame == frame) return k;
    Mesh::AttachKey k = m.attachKeys[attachKeyIndex(m, frame)];
    k.frame = frame;
    m.attachKeys.push_back(k);
    sortAttachKeys(m);
    for (Mesh::AttachKey& q : m.attachKeys) if (q.frame == frame) return q;
    return m.attachKeys.back();
}
// A prop into a socket from this frame: its pivot onto the socket, the socket's axes
static void attachToSocket(App& app, int mi, int si, int frame) {
    if (mi < 0 || mi >= (int)app.scene.meshes.size() || si < 0 || si >= (int)g_sockets.size()) return;
    Mesh& m = app.scene.meshes[mi];
    const Socket& so = g_sockets[si];
    if (m.attachKeys.empty()) { Mesh::AttachKey k0; k0.frame = frame; k0.node = -1; k0.offset = m.userXform; m.attachKeys.push_back(k0); }
    Mesh::AttachKey& k = attachKeyAt(m, frame);
    k.node = so.node;
    k.offset = so.offset * translation((m.pivot + m.pivotOffset) * -1.0f);
    m.attachValid = false;
}
// a socket moved: props sitting in it (keys with its old offset) move with it
static void socketMoved(App& app, int si, const Mat4& oldOffset) {
    const Socket& so = g_sockets[si];
    for (Mesh& m : app.scene.meshes) for (Mesh::AttachKey& k : m.attachKeys) {
        if (k.node != so.node) continue;
        const Mat4 want = oldOffset * translation((m.pivot + m.pivotOffset) * -1.0f);
        bool same = true;
        for (int r = 0; r < 3 && same; r++) for (int c = 0; c < 4; c++) if (std::fabs(k.offset.m[r][c] - want.m[r][c]) > 1e-4f) { same = false; break; }
        if (same) { k.offset = so.offset * translation((m.pivot + m.pivotOffset) * -1.0f); m.attachValid = false; }
    }
}
static void applyAttachments(App& app, double time, bool live) {
    const double frame = time * std::max(1.0, app.scene.fps);
    const int f = (int)std::lround(frame);
    for (Mesh& m : app.scene.meshes) {
        if (m.attachKeys.empty() || m.deleted) continue;
        if (live && m.attachValid) {   // moved / rotated by hand since last frame: key it here (auto-key)
            bool edited = false;
            for (int r = 0; r < 4 && !edited; r++) for (int c = 0; c < 4; c++) if (std::fabs(m.userXform.m[r][c] - m.attachLast.m[r][c]) > 1e-5f) { edited = true; break; }
            if (edited) {
                Mesh::AttachKey& k = attachKeyAt(m, f);
                k.offset = inverse(attachParent(app.nodeWorld, k.node)) * m.userXform;
            }
        }
        m.userXform = attachXform(m, app.nodeWorld, frame);
        m.attachLast = m.userXform;
        m.attachValid = true;
    }
}

static std::map<std::string, float> g_keyApplied;
static std::map<std::string, Mat4> g_keyAppliedM;
static double g_keyTime = -1e30;
static bool g_keyDirty = true;
// ---- Rig controls (curves that drive joints; see RigUI.inc)
struct RigControl {
    char name[48] = "ctrl";
    int shape = 0;                       // 0 circle, 1 square, 2 cube, 3 sphere, 4 arrows (global), 5 diamond, 6 cross
    int axis = 0;                        // which local axis the flat shapes face along
    float color[3] = { 1.0f, 0.85f, 0.1f };
    float size = 0.1f;
    int parent = -1;                     // parent control (its local is relative to it)
    Mat4 local = Mat4::identity(), bindLocal = Mat4::identity();
    int joint = -1;                      // node it drives
    int con = 0;                         // 0 none, 1 parent (move + turn), 2 orient (turn), 3 point (move)
    Mat4 offset = Mat4::identity();      // joint world = control world * offset (at the time it was made)
    int ikUpper = -1, ikLower = -1;      // IK handle: the two-bone chain upper -> lower -> joint (the end)
    int pole = -1;                       // the pole vector control
    bool visible = true;
};
struct RigState { std::vector<RigControl> controls; bool on = true; int sel = -1; bool show = true; };
static RigState g_rig;
// ---- Rig Builder extras (kept beside RigControl so older saved rigs still load)
struct RigControlX {
    int kind = 0;                  // 0 plain, 1 IK handle, 2 pole, 3 bend (bendy limb), 4 IK spine (sub 0 hips, 1 mid, 2 chest),
                                   // 5 face driver (ribbon), 6 eye aim (sub: -1 master, else the eye joint node), 7 eyelid, 8 IK foot
    int sub = 0;
    float ikfk = 1.0f;             // IK handle: 1 IK, 0 FK (keyable "ikfk")
    int fk[3] = { -1, -1, -1 };    // IK handle: the FK controls of upper / lower / end (for blending and matching)
    int spaces[4] = { -1, -1, -1, -1 };   // space parents: control index, -2 world, -1 unused (slot 0 = its own parent)
    float space = 0;               // which space (keyable "space", stepped)
    int ribbon = -1; float u = 0;  // face driver: which ribbon, where along it (0..1)
    int segA = -1, segB = -1;      // bend: the segment's joints (nodes)
    float roll = 0;                // IK foot: roll (keyable "roll"): + rolls onto the ball / toes, - back onto the heel
    int joint2 = -1;               // eyelid / foot: a second node (lid joint / ball joint)
    Mat4 rest = Mat4::identity();  // the control's rest world (drivers measure their move from here)
    float pad[4] = { 0, 0, 0, 0 };
};
static std::vector<RigControlX> g_rigX;
static RigControlX& rx(int i) { if ((int)g_rigX.size() < (int)g_rig.controls.size()) g_rigX.resize(g_rig.controls.size()); return g_rigX[i]; }
// twist joints: take a share of the end joint's twist around the bone
struct RigTwist { int node = -1, start = -1, end = -1; float t = 0.5f; int mode = 0; Mat4 restLocal = Mat4::identity(); };   // mode 0: the end's twist (forearm / shin), 1: cancel the start's (upper arm / thigh)
// face ribbons (lips, brows): joints along a curve follow the drivers around them, like point-on-curve
struct RigRibbon { std::vector<int> joints; std::vector<float> ju; std::vector<Mat4> restLocal; std::vector<int> drivers; std::vector<float> du; };
// IK spine: joints along a curve from the hips control through the mid to the chest
struct RigSpineIK { std::vector<int> joints; int hips = -1, mid = -1, chest = -1; std::vector<Mat4> rest; };
static std::vector<RigTwist> g_twists;
static std::vector<RigRibbon> g_ribbons;
static RigSpineIK g_spineIK;
static void rigExtrasClear() { g_rigX.clear(); g_twists.clear(); g_ribbons.clear(); g_spineIK = RigSpineIK(); }
static void rbResetAll();   // (RigBuild.inc) a new scene: no guides, no builder joints
// ---- Physics edit mode and the ragdoll (see PhysUI.inc)
struct PhysEdit { bool editMode = false; int body = -1; };   // body: index into bodyCapsules()
static PhysEdit g_pe;

struct RagdollJoint { int joint = -1; int parent = -1; float limit = 45.0f; float radius = 0.05f; };   // parent: index into the list
struct Ragdoll {
    bool on = false;
    int startFrame = 0;
    bool selfCollision = true;
    float damping = 0.02f, limitScale = 1.0f, stiffness = 1.0f;
    std::vector<RagdollJoint> joints;
    std::map<int, std::vector<Vec3>> cache;     // frame -> particle positions (the frame before is kept for velocity)
    std::vector<Vec3> rest;                     // start pose positions
    std::vector<Mat4> startPose;                // node worlds at the start (directions to turn from)
    int lastFrame = -1;
};
static Ragdoll g_rd;
static void rigApply(App& app, std::vector<Mat4>& W);
static void ragdollApply(App& app, double time, std::vector<Mat4>& W);
static void evalKeys(App& app, double t);
// ---- The view: app.orbit is a working copy of the camera you look through
static OrbitCamera g_pulled;          // what the view was set to last time (to tell your navigation from keys)
static int g_pulledCam = -2;
static OrbitCamera& viewSource(App& app) {
    if (app.viewCam >= 0 && app.viewCam < (int)app.userCameras.size()) return app.userCameras[app.viewCam].orbit;
    app.viewCam = -1;
    return app.perspOrbit;
}
static void pushView(App& app) {   // your navigation since the last pull goes into that camera
    if (g_pulledCam == -2) { viewSource(app) = app.orbit; g_pulled = app.orbit; g_pulledCam = app.viewCam; return; }   // first time: the view is the camera
    if (g_pulledCam == app.viewCam && std::memcmp(&app.orbit, &g_pulled, sizeof(OrbitCamera)) != 0) viewSource(app) = app.orbit;
}
static void pullView(App& app) {
    app.orbit = viewSource(app);
    g_pulled = app.orbit; g_pulledCam = app.viewCam;
}
static void showToast(App& app, const std::string& text);
// Look through a saved camera (i >= 0) or the perspective camera (-1). byHand: you picked it (turns cuts off)
static void setViewCam(App& app, int i, bool byHand = true) {
    pushView(app);
    if (byHand && app.useCuts && !app.cuts.empty()) { app.useCuts = false; showToast(app, "Camera cuts off (you picked a camera) - Timeline > Camera cuts turns them back on"); }
    app.viewCam = (i >= 0 && i < (int)app.userCameras.size()) ? i : -1;
    app.activeCamera = -1;
    app.camAnim = false;
    pullView(app);
}
static int cutCameraAt(const App& app, double t) {
    const int f = (int)std::floor(t * std::max(1.0, app.scene.fps) + 1e-4);
    int best = -100000, cam = -2;
    for (const App::Cut& c : app.cuts) if (c.frame <= f && c.frame > best) { best = c.frame; cam = c.cam; }
    if (cam == -2 && !app.cuts.empty()) {   // before the first cut: the first one's camera
        best = 1 << 30;
        for (const App::Cut& c : app.cuts) if (c.frame < best) { best = c.frame; cam = c.cam; }
    }
    return cam;
}
static void computePose(App& app, double time, float turntableDegrees) {
    pushView(app);
    evalKeys(app, time);
    if (app.useCuts && !app.cuts.empty()) {   // camera cuts pick who we look through
        int cam = cutCameraAt(app, time);
        if (cam >= 1000) { if (cam - 1000 < (int)app.scene.cameras.size()) { app.activeCamera = cam - 1000; app.viewCam = -1; } }
        else { app.activeCamera = -1; app.viewCam = (cam >= 0 && cam < (int)app.userCameras.size()) ? cam : -1; }
    }
    pullView(app);
    app.shakeTime = time;
    app.poseAngle = turntableDegrees;
    app.scene.updateSequence();   // sequencer tracks: bakes what changed (cheap otherwise)
    app.scene.evaluate(time, app.nodeWorld);
    Mat4 r = app.modelXform;
    if (turntableDegrees != 0.0f) {
        Vec3 p = characterPivot(app);
        r = translation(p) * rotationY(turntableDegrees) * translation(-p) * r;
    }
    // The main character's own move / turn applies to its nodes; added characters have their own
    // (Scene::extras[k].xform), and the turntable spins the whole stage.
    Mat4 spin = Mat4::identity();
    if (turntableDegrees != 0.0f) { Vec3 p = characterPivot(app); spin = translation(p) * rotationY(turntableDegrees) * translation(-p); }
    const int mainN = app.scene.mainNodeCount();
    for (size_t i = 0; i < app.nodeWorld.size(); i++) app.nodeWorld[i] = ((int)i < mainN ? r : spin) * app.nodeWorld[i];
    rigApply(app, app.nodeWorld);   // controls drive their joints (FK, IK)
    ragdollApply(app, time, app.nodeWorld);   // from its start frame the ragdoll takes over
    applyAttachments(app, time, !app.job.active && !app.bake.active);
    if (app.settings.smear && app.scene.currentClip >= 0) {   // the pose a frame earlier, for the motion smear
        app.scene.evaluate(time - 1.0 / std::max(1.0, app.scene.fps), app.prevNodeWorld);
        for (size_t i = 0; i < app.prevNodeWorld.size(); i++) app.prevNodeWorld[i] = ((int)i < mainN ? r : spin) * app.prevNodeWorld[i];
    } else app.prevNodeWorld.clear();
}

static void growBounds(Vec3& mn, Vec3& mx, const Mat4& m, const Vec3& a, const Vec3& b) {
    for (int c = 0; c < 8; c++) {
        Vec3 p((c & 1) ? b.x : a.x, (c & 2) ? b.y : a.y, (c & 4) ? b.z : a.z);
        p = m.transformPoint(p);
        mn = vmin(mn, p); mx = vmax(mx, p);
    }
}

// Bounds of the live model plus every visible snapshot (used for shadows and framing).
static void updateBounds(App& app) {
    app.scene.computeBounds(app.nodeWorld, app.boundsMin, app.boundsMax);
    for (const App::Snapshot& sn : app.snapshots)
        if (sn.visible) growBounds(app.boundsMin, app.boundsMax, sn.root, sn.bmin, sn.bmax);
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* d, size_t n) { const uint8_t* b = (const uint8_t*)d; for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; } };
    mix(app.modelXform.m, sizeof(app.modelXform.m));
    for (const Scene::ExtraChar& e : app.scene.extras) { mix(e.xform.m, sizeof(e.xform.m)); mix(&e.removed, 1); }
    int clip = app.scene.currentClip; mix(&clip, sizeof clip);
    size_t nm = app.scene.meshes.size(), ns = app.snapshots.size(); mix(&nm, sizeof nm); mix(&ns, sizeof ns);
    for (const Mesh& m : app.scene.meshes) { mix(m.userXform.m, sizeof(m.userXform.m)); mix(&m.visible, 1); mix(&m.deleted, 1); }
    if (h != app.stageKey || app.stageMin.x > app.stageMax.x) { app.stageMin = app.boundsMin; app.stageMax = app.boundsMax; app.stageKey = h; }
    else { app.stageMin = vmin(app.stageMin, app.boundsMin); app.stageMax = vmax(app.stageMax, app.boundsMax); }
}

static void simulate(App& app, double dt, bool reset) {
    if (!app.physics.settings.enabled) return;
    if (reset) app.physics.reset(app.scene, app.nodeWorld);
    else app.physics.step(app.scene, app.nodeWorld, dt);
}

static int frameOf(const App& app, double t) { return (int)std::lround(t * app.scene.fps); }

// ---- Simulation cache ("bake"): a fingerprint of everything that changes the result
static uint64_t simCacheKey(const App& app) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* d, size_t n) { const uint8_t* b = (const uint8_t*)d; for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; } };
    auto f = [&](float v) { mix(&v, sizeof v); };
    auto i = [&](int v) { mix(&v, sizeof v); };
    auto m = [&](const Mat4& x) { mix(x.m, sizeof x.m); };
    const PhysicsSettings& p = app.physics.settings;
    i(p.enabled); f(p.gravity); f(p.windStrength); f(p.windDirection); f(p.windTurbulence);
    mix(p.springKeywords, strnlen(p.springKeywords, sizeof p.springKeywords));
    f(p.springStiffness); f(p.springDamping); f(p.springGravity); f(p.springRadius);
    f(p.clothStretch); f(p.clothBend); f(p.clothDamping); f(p.clothThickness); i(p.clothIterations); i(p.clothMaxParticles);
    i(p.bodyColliders); f(p.colliderScale); i(p.groundCollision);
    for (const ClothMeshSettings& c : app.physics.clothMeshes) { i(c.enabled); i(c.colorSet); i(c.channel); i(c.invert); f(c.maxDistance); }
    for (uint8_t mc : app.physics.meshColliders) i(mc);
    for (const App::Collider& c : app.colliders) { i(c.enabled); i(c.shape); m(c.xform); f(c.radius); f(c.halfLength); i(c.linkedMesh); }
    for (const Mesh& me : app.scene.meshes) { m(me.userXform); i(me.subdivLevel); }
    m(app.modelXform);
    i(app.scene.currentClip);
    i((int)app.scene.meshes.size());
    return h;
}
static void clearSimCache(App& app) {
    app.simCache.frames.clear();
    app.simCache.bytes = 0;
    app.simCache.chain = false;
}
#define kSimCacheLimit ((size_t)app.cacheMB << 20)   // stop caching past this much memory (Preferences)
static void cacheStore(App& app, int frame) {
    App::SimCache& c = app.simCache;
    if (c.frames.count(frame)) return;
    size_t b = app.physics.stateBytes();
    if (c.bytes + b > kSimCacheLimit) return;
    app.physics.saveState(c.frames[frame]);
    c.bytes += b;
}

// The live simulation for this frame: replay the cache when it has the frame, else simulate (and cache).
static void simulateLive(App& app, double dt, bool jumped) {
    PhysicsSettings& ps = app.physics.settings;
    if (!ps.enabled) { clearSimCache(app); return; }
    App::SimCache& c = app.simCache;
    uint64_t key = simCacheKey(app);
    if (key != c.key) { clearSimCache(app); c.key = key; }
    const bool cacheable = !app.turntable && app.scene.currentClip >= 0 && !app.grabbing;
    const int frame = frameOf(app, app.time);
    const int first = frameOf(app, app.scene.timeBegin());
    auto t0 = std::chrono::steady_clock::now();
    bool done = false;
    if (cacheable) {
        auto it = c.frames.find(frame);
        if (it != c.frames.end()) {
            if (app.physics.loadState(it->second, app.scene, app.nodeWorld)) { c.chain = true; c.loaded = frame; done = true; }
            else clearSimCache(app);   // the cloth / hair changed shape since it was cached
        }
    }
    if (!done) {
        if (jumped) {
            simulate(app, dt, true);
            c.chain = frame == first;   // from the first frame the result is the same as playing through
        } else {
            // Carry on from a cached frame: step by the time since that frame, not since the last redraw
            if (c.loaded >= 0 && app.playing) {
                double since = app.time - c.loaded / app.scene.fps;
                if (since > 0 && since < 0.5) dt = since;
            }
            simulate(app, dt, false);
            if (app.grabbing || dt <= 0 || !app.playing) c.chain = false;
        }
        c.loaded = -1;
        if (cacheable && c.chain && app.playing) cacheStore(app, frame);
    }
    float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
    app.physicsMs = app.physicsMs * 0.9f + ms * 0.1f;
}

static void startBake(App& app) {
    if (app.scene.currentClip < 0 || !app.physics.settings.enabled) return;
    clearSimCache(app);
    app.simCache.key = simCacheKey(app);
    App::Bake& b = app.bake;
    b.active = true;
    b.first = frameOf(app, app.scene.timeBegin());
    b.last = frameOf(app, app.scene.timeEnd());
    b.frame = b.first;
    b.savedTime = app.time;
    b.savedPlaying = app.playing;
    app.playing = false;
}
// Simulates the whole clip a slice at a time (so the window stays responsive), storing every frame.
static void stepBake(App& app) {
    App::Bake& b = app.bake;
    if (!b.active) return;
    auto t0 = std::chrono::steady_clock::now();
    const double fd = 1.0 / app.scene.fps;
    while (b.frame <= b.last) {
        computePose(app, b.frame * fd, 0.0f);
        simulate(app, fd, b.frame == b.first);
        cacheStore(app, b.frame);
        b.frame++;
        if (app.simCache.bytes >= kSimCacheLimit) { app.message = "Bake stopped: out of cache memory (lower Cloth resolution)."; b.frame = b.last + 1; }
        if (std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count() > 30.0f) break;
    }
    app.time = std::min(b.frame, b.last) * fd;   // the timeline follows the bake
    if (b.frame > b.last) {
        b.active = false;
        app.time = b.savedTime;
        app.playing = b.savedPlaying;
        app.simCache.chain = false;
        app.timeJumped = true;   // next frame loads the cached state for the current time
    }
}

// Everything to draw: the live model first, then the snapshots.
static std::vector<DrawInstance> buildInstances(App& app, bool includeSnapshots = true) {
    std::vector<DrawInstance> list;
    DrawInstance live;
    live.nodeWorld = &app.nodeWorld;
    if (!app.prevNodeWorld.empty()) live.prevNodeWorld = &app.prevNodeWorld;
    for (int mi = 0; mi < (int)app.scene.meshes.size(); mi++) live.cloth.push_back(app.physics.clothVertices(mi));
    list.push_back(live);
    if (includeSnapshots)
        for (const App::Snapshot& sn : app.snapshots) {
            DrawInstance d;
            d.nodeWorld = sn.visible ? &sn.data->world : nullptr;   // hidden snapshots keep their slot
            d.root = sn.root;
            for (const auto& c : sn.data->cloth) d.cloth.push_back(c.empty() ? nullptr : &c);
            list.push_back(d);
        }
    return list;
}


static void sceneLoaded(App& app) {
    cancelEyedropper();   // it may point at a colour of the old scene
    app.playStart = app.playEnd = -1;
    app.renderer.uploadScene(app.scene);
    // The demo's ball becomes a normal collider that follows the ball mesh (move it with the gizmo).
    app.colliders.clear();
    app.userCameras.clear();
    app.viewCam = -1; app.cuts.clear(); app.useCuts = true; g_pulledCam = -2;
    app.groups.clear();
    app.multi.clear();
    for (const Scene::Sphere& sp : app.scene.demoColliders) {
        App::Collider c;
        c.name = "Ball collider";
        c.radius = sp.radius;
        c.linkedMesh = app.scene.meshes.empty() ? -1 : 0;
        c.localCenter = sp.center;
        c.xform = translation(sp.center);
        app.colliders.push_back(c);
    }
    app.scene.demoColliders.clear();
    app.physics.setup(app.scene);
    snprintf(app.springKeywordsEdit, sizeof(app.springKeywordsEdit), "%s", app.physics.settings.springKeywords);
    if (app.scene.displayName == "Cloth demo" && app.physics.clothMeshes.size() > 1) app.physics.clothMeshes[1].maxDistance = 5.0f;
    app.snapshots.clear();
    app.modelXform = Mat4::identity();
    app.selKind = App::SelNone; app.selIndex = -1;
    app.time = app.scene.timeBegin();
    app.activeCamera = -1;
    app.turntableAngle = 0;
    app.turntablePivot = Vec3(0, 0, 0);
    computePose(app, app.time, 0);
    updateBounds(app);
    app.turntablePivot = (app.boundsMin + app.boundsMax) * 0.5f;
    app.turntablePivot.y = app.scene.groundHeight;
    frameCamera(app);
    app.exportStart = frameOf(app, app.scene.timeBegin());
    app.exportEnd = frameOf(app, app.scene.timeEnd());
    if (app.exportEnd <= app.exportStart) app.exportEnd = app.exportStart + 119; // 4s turntable for still models
    app.playing = app.scene.currentClip >= 0 || app.physics.clothCount() > 0;
    app.exportTurntable = app.scene.currentClip < 0 && app.physics.clothCount() == 0; // still models: default to a 360 spin
    // Joints: shown by default only when the file is just a skeleton.
    app.settings.showJoints = app.scene.meshes.empty();
    app.jointsInRenders = app.scene.meshes.empty();
    app.timeJumped = true;
    snprintf(app.exportName, sizeof(app.exportName), "%s", stemName(app.scene.displayName).c_str());
    app.undoStack.clear(); app.redoStack.clear(); app.undoValid = false;   // history belongs to one scene
    app.cleanPending = true; app.geoDirty = false;
    rbResetAll();
    app.retargetReport.clear();
    app.grabbing = false;
}

static void clearKeys(App& app) { app.curves.clear(); g_keyApplied.clear(); g_keyAppliedM.clear(); g_keyDirty = true; app.scene.keyRange = 0; g_rig.controls.clear(); rigExtrasClear(); g_rig.sel = -1; g_rd = Ragdoll(); g_pe.body = -1; app.physics.bodyEdits.clear(); }
static void loadFile(App& app, const std::string& path) {
    std::string err;
    clearKeys(app);
    app.renderer.releaseScene();
    if (!app.scene.loadFile(path, err)) {
        app.message = "Could not load:\n" + path + "\n\n" + err;
        app.scene.makeDefault();
    }
    sceneLoaded(app);
}

static void loadDemo(App& app, bool cloth) {
    clearKeys(app);
    app.renderer.releaseScene();
    if (cloth) app.scene.makeClothDemo(); else app.scene.makeDefault();
    sceneLoaded(app);
    if (!cloth) app.playing = false;
}

// Unreal-style: play another FBX's animation on the loaded skeleton.
// ---------------------------------------------------------------------------
// Export the playing clip as an FBX (ASCII 7.4): the skeleton with a key on every frame, the
// way Stager plays it (after retargeting). Import it in Maya to compare with the original.
// ---------------------------------------------------------------------------
static void eulerXYZ(const Mat4& m, Vec3& outDeg) {
    // Columns normalised (drop scale). FBX / Maya "XYZ" order: R = Rz * Ry * Rx.
    Vec3 c0 = normalize(Vec3(m.m[0][0], m.m[1][0], m.m[2][0]));
    Vec3 c1 = normalize(Vec3(m.m[0][1], m.m[1][1], m.m[2][1]));
    Vec3 c2 = normalize(Vec3(m.m[0][2], m.m[1][2], m.m[2][2]));
    float r20 = c0.z, r21 = c1.z, r22 = c2.z, r10 = c0.y, r00 = c0.x, r01 = c1.x, r11 = c1.y;
    float x, y, z;
    if (std::fabs(r20) < 0.99999f) {
        y = std::asin(-std::clamp(r20, -1.0f, 1.0f));
        x = std::atan2(r21, r22);
        z = std::atan2(r10, r00);
    } else {   // gimbal lock: put it all in X
        y = r20 < 0 ? kPi * 0.5f : -kPi * 0.5f;
        z = 0;
        x = std::atan2(r20 < 0 ? r01 : -r01, r11);
    }
    outDeg = Vec3(x, y, z) * (180.0f / kPi);
}

static void simulate(App& app, double dt, bool reset);
static bool exportAnimationFbx(App& app, const std::string& path, std::string& error) {
    const Scene& sc = app.scene;
    // the skeleton in use (not one the Rig Builder set aside), parents re-numbered
    std::vector<Joint> js;
    {
        std::vector<int> remap(sc.joints.size(), -1);
        for (size_t j = 0; j < sc.joints.size(); j++) if (sc.joints[j].owner >= 0) { remap[j] = (int)js.size(); js.push_back(sc.joints[j]); }
        for (Joint& j : js) j.parent = j.parent >= 0 ? remap[j.parent] : -1;
    }
    if (js.empty()) { error = "There's no skeleton to export."; return false; }
    const double fps = sc.fps > 0 ? sc.fps : 30.0;
    const int first = frameOf(app, sc.timeBegin()), last = std::max(first, frameOf(app, sc.timeEnd()));
    const int F = last - first + 1;
    const size_t J = js.size();
    // Sample every frame: local translation (cm), rotation (degrees, XYZ), scale
    std::vector<Vec3> T(J * F), R(J * F), S(J * F);
    std::vector<Mat4> world;
    // What you see: the clip plus your keys, the rig, the ragdoll and spring / hair joints (simulated from
    // the first frame), without the character's own placement in the stage.
    const Mat4 unplace = inverse(app.modelXform);
    const int mainN = sc.mainNodeCount();
    for (int f = 0; f < F; f++) {
        computePose(app, (first + f) / fps, 0.0f);
        simulate(app, 1.0 / fps, f == 0);
        world = app.nodeWorld;
        for (int i = 0; i < mainN && i < (int)world.size(); i++) world[i] = unplace * world[i];
        for (size_t j = 0; j < J; j++) {
            const Joint& jt = js[j];
            Mat4 parent = jt.parent >= 0 ? world[js[jt.parent].node] : Mat4::identity();
            Mat4 local = inverse(parent) * world[jt.node];
            Vec3 e;
            eulerXYZ(local, e);
            if (f > 0) {   // keep curves continuous (no 180 / 360 flips)
                const Vec3& p = R[(size_t)(f - 1) * J + j];
                auto wrapNear = [](float v, float ref) { while (v - ref > 180.0f) v -= 360.0f; while (v - ref < -180.0f) v += 360.0f; return v; };
                e = Vec3(wrapNear(e.x, p.x), wrapNear(e.y, p.y), wrapNear(e.z, p.z));
            }
            size_t k = (size_t)f * J + j;
            T[k] = local.translation() * 100.0f;
            R[k] = e;
            S[k] = Vec3(length(Vec3(local.m[0][0], local.m[1][0], local.m[2][0])), length(Vec3(local.m[0][1], local.m[1][1], local.m[2][1])),
                        length(Vec3(local.m[0][2], local.m[1][2], local.m[2][2])));
        }
    }
    computePose(app, app.time, app.turntableAngle);   // back to the frame you were on
    app.timeJumped = true;
    FILE* f = _wfopen(toWide(path).c_str(), L"wb");
    if (!f) { error = "Couldn't write to that file (is it open in another program?)."; return false; }
    const long long ktSec = 46186158000LL;
    const long long tStart = (long long)std::llround(first * (double)ktSec / fps), tStop = (long long)std::llround(last * (double)ktSec / fps);
    std::string clipName = sc.currentClip >= 0 && sc.currentClip < (int)sc.clips.size() ? sc.clips[sc.currentClip].name : std::string("Take 001");
    for (char& c : clipName) if (c == '"') c = '\'';
    long long nextId = 1000000;
    auto id = [&]() { return nextId++; };

    fprintf(f, "; FBX 7.4.0 project file\n; Exported from Stager %s\n\n", kVersion);
    fprintf(f, "FBXHeaderExtension:  {\n\tFBXHeaderVersion: 1003\n\tFBXVersion: 7400\n\tCreator: \"Stager %s\"\n}\n", kVersion);
    fprintf(f, "GlobalSettings:  {\n\tVersion: 1000\n\tProperties70:  {\n"
               "\t\tP: \"UpAxis\", \"int\", \"Integer\", \"\",1\n\t\tP: \"UpAxisSign\", \"int\", \"Integer\", \"\",1\n"
               "\t\tP: \"FrontAxis\", \"int\", \"Integer\", \"\",2\n\t\tP: \"FrontAxisSign\", \"int\", \"Integer\", \"\",1\n"
               "\t\tP: \"CoordAxis\", \"int\", \"Integer\", \"\",0\n\t\tP: \"CoordAxisSign\", \"int\", \"Integer\", \"\",1\n"
               "\t\tP: \"UnitScaleFactor\", \"double\", \"Number\", \"\",1\n\t\tP: \"OriginalUnitScaleFactor\", \"double\", \"Number\", \"\",1\n"
               "\t\tP: \"TimeMode\", \"enum\", \"\", \"\",14\n\t\tP: \"CustomFrameRate\", \"double\", \"Number\", \"\",%g\n"
               "\t\tP: \"TimeSpanStart\", \"KTime\", \"Time\", \"\",%lld\n\t\tP: \"TimeSpanStop\", \"KTime\", \"Time\", \"\",%lld\n\t}\n}\n",
            fps, tStart, tStop);
    const size_t curves = J * 9;
    fprintf(f, "Definitions:  {\n\tVersion: 100\n\tCount: %zu\n", 2 + J * 2 + J * 3 + curves);
    fprintf(f, "\tObjectType: \"GlobalSettings\" {\n\t\tCount: 1\n\t}\n");
    fprintf(f, "\tObjectType: \"Model\" {\n\t\tCount: %zu\n\t}\n", J);
    fprintf(f, "\tObjectType: \"NodeAttribute\" {\n\t\tCount: %zu\n\t}\n", J);
    fprintf(f, "\tObjectType: \"AnimationStack\" {\n\t\tCount: 1\n\t}\n\tObjectType: \"AnimationLayer\" {\n\t\tCount: 1\n\t}\n");
    fprintf(f, "\tObjectType: \"AnimationCurveNode\" {\n\t\tCount: %zu\n\t}\n\tObjectType: \"AnimationCurve\" {\n\t\tCount: %zu\n\t}\n}\n", J * 3, curves);

    std::vector<long long> modelId(J), attrId(J);
    std::string conn;
    char line[512];
    fprintf(f, "Objects:  {\n");
    for (size_t j = 0; j < J; j++) {
        modelId[j] = id(); attrId[j] = id();
        std::string nm = js[j].name;
        for (char& c : nm) if (c == '"') c = '_';
        const Vec3& t = T[j]; const Vec3& r = R[j]; const Vec3& s = S[j];
        fprintf(f, "\tNodeAttribute: %lld, \"NodeAttribute::%s\", \"LimbNode\" {\n\t\tTypeFlags: \"Skeleton\"\n\t}\n", attrId[j], nm.c_str());
        fprintf(f, "\tModel: %lld, \"Model::%s\", \"LimbNode\" {\n\t\tVersion: 232\n\t\tProperties70:  {\n"
                   "\t\t\tP: \"Lcl Translation\", \"Lcl Translation\", \"\", \"A\",%.6f,%.6f,%.6f\n"
                   "\t\t\tP: \"Lcl Rotation\", \"Lcl Rotation\", \"\", \"A\",%.6f,%.6f,%.6f\n"
                   "\t\t\tP: \"Lcl Scaling\", \"Lcl Scaling\", \"\", \"A\",%.6f,%.6f,%.6f\n"
                   "\t\t}\n\t\tShading: Y\n\t\tCulling: \"CullingOff\"\n\t}\n",
                modelId[j], nm.c_str(), t.x, t.y, t.z, r.x, r.y, r.z, s.x, s.y, s.z);
        int p = js[j].parent;
        snprintf(line, sizeof(line), "\tC: \"OO\",%lld,%lld\n\tC: \"OO\",%lld,%lld\n", modelId[j], p >= 0 ? modelId[p] : 0LL, attrId[j], modelId[j]);
        conn += line;
    }
    long long stackId = id(), layerId = id();
    fprintf(f, "\tAnimationStack: %lld, \"AnimStack::%s\", \"\" {\n\t\tProperties70:  {\n"
               "\t\t\tP: \"LocalStart\", \"KTime\", \"Time\", \"\",%lld\n\t\t\tP: \"LocalStop\", \"KTime\", \"Time\", \"\",%lld\n"
               "\t\t\tP: \"ReferenceStart\", \"KTime\", \"Time\", \"\",%lld\n\t\t\tP: \"ReferenceStop\", \"KTime\", \"Time\", \"\",%lld\n\t\t}\n\t}\n",
            stackId, clipName.c_str(), tStart, tStop, tStart, tStop);
    fprintf(f, "\tAnimationLayer: %lld, \"AnimLayer::BaseLayer\", \"\" {\n\t}\n", layerId);
    snprintf(line, sizeof(line), "\tC: \"OO\",%lld,%lld\n", layerId, stackId);
    conn += line;
    static const char* chanName[3] = { "T", "R", "S" };
    static const char* propName[3] = { "Lcl Translation", "Lcl Rotation", "Lcl Scaling" };
    static const char* axis[3] = { "X", "Y", "Z" };
    std::string times;
    for (int k = 0; k < F; k++) {
        if (k) times += ',';
        times += std::to_string((long long)std::llround((first + k) * (double)ktSec / fps));
    }
    for (size_t j = 0; j < J; j++) {
        for (int c = 0; c < 3; c++) {
            const std::vector<Vec3>& src = c == 0 ? T : c == 1 ? R : S;
            long long cn = id();
            const Vec3& d0 = src[j];
            fprintf(f, "\tAnimationCurveNode: %lld, \"AnimCurveNode::%s\", \"\" {\n\t\tProperties70:  {\n"
                       "\t\t\tP: \"d|X\", \"Number\", \"\", \"A\",%.6f\n\t\t\tP: \"d|Y\", \"Number\", \"\", \"A\",%.6f\n\t\t\tP: \"d|Z\", \"Number\", \"\", \"A\",%.6f\n\t\t}\n\t}\n",
                    cn, chanName[c], d0.x, d0.y, d0.z);
            snprintf(line, sizeof(line), "\tC: \"OO\",%lld,%lld\n\tC: \"OP\",%lld,%lld, \"%s\"\n", cn, layerId, cn, modelId[j], propName[c]);
            conn += line;
            for (int a = 0; a < 3; a++) {
                long long cv = id();
                fprintf(f, "\tAnimationCurve: %lld, \"AnimCurve::\", \"\" {\n\t\tDefault: %.6f\n\t\tKeyVer: 4009\n\t\tKeyTime: *%d {\n\t\t\ta: %s\n\t\t}\n\t\tKeyValueFloat: *%d {\n\t\t\ta: ",
                        cv, (&d0.x)[a], F, times.c_str(), F);
                for (int k = 0; k < F; k++) fprintf(f, k ? ",%.6g" : "%.6g", (&src[(size_t)k * J + j].x)[a]);
                fprintf(f, "\n\t\t}\n\t\tKeyAttrFlags: *1 {\n\t\t\ta: 24836\n\t\t}\n\t\tKeyAttrDataFloat: *4 {\n\t\t\ta: 0,0,218434821,0\n\t\t}\n"
                           "\t\tKeyAttrRefCount: *1 {\n\t\t\ta: %d\n\t\t}\n\t}\n", F);
                snprintf(line, sizeof(line), "\tC: \"OP\",%lld,%lld, \"d|%s\"\n", cv, cn, axis[a]);
                conn += line;
            }
        }
    }
    fprintf(f, "}\nConnections:  {\n%s}\n", conn.c_str());
    bool ok = ferror(f) == 0;
    fclose(f);
    if (!ok) error = "Writing the file failed (disk full?).";
    return ok;
}

static void exportAnimationDialog(App& app) {
    if (app.scene.joints.empty()) { app.message = "There's no skeleton to export."; return; }
    std::string clip = app.scene.currentClip >= 0 && app.scene.currentClip < (int)app.scene.clips.size() ? app.scene.clips[app.scene.currentClip].name : "animation";
    std::string p = saveFileDialog(app.hwnd, L"FBX animation (*.fbx)\0*.fbx\0", L"fbx", stemName(clip) + ".fbx");
    if (p.empty()) return;
    std::string err;
    if (exportAnimationFbx(app, p, err)) app.message = "Exported the animation as you see it - the clip with your keys, rig edits, ragdoll and\nhair / spring joints baked on - as the skeleton with a key on every frame, in cm, to:\n" + p +
                                                       "\n\nUnreal: import it onto your character's skeleton (Import Animations).";
    else app.message = "Could not export the animation:\n\n" + err;
}

static void importAnimationDialog(App& app) {
    std::string p = openFileDialog(app.hwnd);
    if (p.empty()) return;
    std::string err;
    int matched = 0, total = 0;
    int added = app.scene.importAnimation(p, err, matched, total);
    if (added == 0) { app.message = "Could not use that animation:\n\n" + err; return; }
    app.scene.selectClip((int)app.scene.clips.size() - added);
    app.time = app.scene.timeBegin();
    app.exportStart = frameOf(app, app.scene.timeBegin());
    app.exportEnd = frameOf(app, app.scene.timeEnd());
    app.playing = true;
    app.timeJumped = true;
    char buf[256];
    const int mainMissing = (int)app.scene.lastRetargetMissing.size();
    const int helpers = std::max(0, total - matched - mainMissing);
    snprintf(buf, sizeof(buf), "%d of %d joints follow the animation", matched, total);
    app.retargetReport = buf;
    std::string msg = std::string("Added the animation. ") + buf + ".";
    if (helpers > 0) {
        char h[400];
        snprintf(h, sizeof(h), "\n\n%d of your joints have no partner in that file - usually helper joints a Mixamo-style skeleton doesn't have: "
                               "twist and roll joints, IK / pole targets, finger tips and end joints, face, props, attach points. "
                               "They keep their rest pose relative to their parent, so they still move with the body. That's normal.", helpers);
        msg += h;
    }
    if (mainMissing > 0) {
        std::string list;
        for (int i = 0; i < mainMissing && i < 12; i++) list += "\n  - " + app.scene.lastRetargetMissing[i];
        if (mainMissing > 12) list += "\n  ... and " + std::to_string(mainMissing - 12) + " more";
        msg += "\n\nThese main joints had no match (check their names):" + list +
               "\n\nMatching works by name: Mixamo, Unreal, Maya HumanIK and most custom names like L_UpperArm are understood.";
    }
    if (helpers > 0 || mainMissing > 0) app.message = msg;
}

// ZBrush Shift+S: leave a frozen copy of the current pose, then keep animating / moving the live model.
static void takeSnapshot(App& app) {
    App::Snapshot sn;
    auto data = std::make_shared<App::SnapData>();
    data->world = app.nodeWorld;
    for (int mi = 0; mi < (int)app.scene.meshes.size(); mi++) {
        const std::vector<Vertex>* c = app.physics.clothVertices(mi);
        data->cloth.push_back(c ? *c : std::vector<Vertex>());
    }
    sn.data = data;
    app.scene.computeBounds(app.nodeWorld, sn.bmin, sn.bmax);
    sn.center = (sn.bmin + sn.bmax) * 0.5f;
    sn.center.y = sn.bmin.y;
    char name[64];
    snprintf(name, sizeof(name), "Snapshot %zu  (frame %d)", app.snapshots.size() + 1, frameOf(app, app.time));
    sn.name = name;
    app.snapshots.push_back(std::move(sn));
}

// ---------------------------------------------------------------------------
// Picking: which mesh is under the mouse? (CPU ray test, only on click)
// ---------------------------------------------------------------------------
static bool rayTriangle(const Vec3& o, const Vec3& d, const Vec3& a, const Vec3& b, const Vec3& c, float& t) {
    Vec3 e1 = b - a, e2 = c - a, p = cross(d, e2);
    float det = dot(e1, p);
    if (std::fabs(det) < 1e-12f) return false;
    float inv = 1.0f / det;
    Vec3 s = o - a;
    float u = dot(s, p) * inv;
    if (u < 0 || u > 1) return false;
    Vec3 q = cross(s, e1);
    float v = dot(d, q) * inv;
    if (v < 0 || u + v > 1) return false;
    t = dot(e2, q) * inv;
    return t > 0;
}

// Ray through a viewport point (nx, ny in -1..1).
static void mouseRay(const CameraView& cam, float nx, float ny, Vec3& o, Vec3& d) {
    Mat4 inv = inverse(cam.proj * cam.view);
    auto unproject = [&](float z) {
        float v[4] = { nx, ny, z, 1 }, r[4];
        for (int i = 0; i < 4; i++) r[i] = inv.m[i][0] * v[0] + inv.m[i][1] * v[1] + inv.m[i][2] * v[2] + inv.m[i][3] * v[3];
        return Vec3(r[0] / r[3], r[1] / r[3], r[2] / r[3]);
    };
    o = unproject(0.0f);
    d = normalize(unproject(1.0f) - o);
}

static float maxScale(const Mat4& m) {
    float sx = length(Vec3(m.m[0][0], m.m[1][0], m.m[2][0]));
    float sy = length(Vec3(m.m[0][1], m.m[1][1], m.m[2][1]));
    float sz = length(Vec3(m.m[0][2], m.m[1][2], m.m[2][2]));
    return std::max(sx, std::max(sy, sz));
}

// World-space shape of a collider (follows its mesh when linked).
static Capsule colliderWorld(const App& app, const App::Collider& c) {
    Capsule k;
    if (c.linkedMesh >= 0 && c.linkedMesh < (int)app.scene.meshes.size()) {
        const Mesh& m = app.scene.meshes[c.linkedMesh];
        Mat4 w = m.userXform;
        if (!m.instanceNodes.empty()) w = m.userXform * instanceWorld(app.nodeWorld, m, 0);
        k.a = k.b = w.transformPoint(c.localCenter);
        k.radius = c.radius * maxScale(w);
        return k;
    }
    float h = c.shape == 1 ? c.halfLength : 0.0f;
    k.a = c.xform.transformPoint(Vec3(0, -h, 0));
    k.b = c.xform.transformPoint(Vec3(0, h, 0));
    k.radius = c.radius * maxScale(c.xform);
    return k;
}

// Ray vs capsule (sampled closest approach; plenty for clicking).
static bool rayCapsule(const Vec3& o, const Vec3& d, const Capsule& k, float& t) {
    float best = 1e30f;
    bool hit = false;
    for (int i = 0; i <= 16; i++) {
        Vec3 c = k.a + (k.b - k.a) * (i / 16.0f);
        Vec3 oc = o - c;
        float b = dot(oc, d), cc = dot(oc, oc) - k.radius * k.radius;
        float disc = b * b - cc;
        if (disc < 0) continue;
        float tt = -b - std::sqrt(disc);
        if (tt > 0 && tt < best) { best = tt; hit = true; }
        if (k.a.x == k.b.x && k.a.y == k.b.y && k.a.z == k.b.z) break;
    }
    t = best;
    return hit;
}

// Wireframe circles for colliders (drawn as debug lines).
static void colliderWire(const Capsule& k, std::vector<Vec3>& out) {
    const int N = 24;
    Vec3 axis = k.b - k.a;
    float len = length(axis);
    Vec3 up = len > 1e-6f ? axis * (1.0f / len) : Vec3(0, 1, 0);
    Vec3 side = std::fabs(up.y) < 0.9f ? normalize(cross(up, Vec3(0, 1, 0))) : normalize(cross(up, Vec3(1, 0, 0)));
    Vec3 fwd = cross(up, side);
    auto circle = [&](const Vec3& c, const Vec3& u, const Vec3& v) {
        for (int i = 0; i < N; i++) {
            float a0 = 2 * kPi * i / N, a1 = 2 * kPi * (i + 1) / N;
            out.push_back(c + (u * std::cos(a0) + v * std::sin(a0)) * k.radius);
            out.push_back(c + (u * std::cos(a1) + v * std::sin(a1)) * k.radius);
        }
    };
    circle(k.a, side, fwd);
    if (len > 1e-6f) {
        circle(k.b, side, fwd);
        for (const Vec3& s : { side, side * -1.0f, fwd, fwd * -1.0f }) { out.push_back(k.a + s * k.radius); out.push_back(k.b + s * k.radius); }
    }
    circle((k.a + k.b) * 0.5f, up, side);
    circle((k.a + k.b) * 0.5f, up, fwd);
}

// A mesh's vertices where they are now (skinned / cloth / instanced), in world space
static void meshWorldPoints(App& app, int mi, std::vector<Vec3>& out) {
    out.clear();
    if (mi < 0 || mi >= (int)app.scene.meshes.size()) return;
    const Mesh& m = app.scene.meshes[mi];
    const std::vector<Mat4>& W = app.nodeWorld;
    const std::vector<Vertex>* cloth = app.physics.clothVertices(mi);
    if (cloth && cloth->size() != m.vertices.size()) cloth = nullptr;
    std::vector<Mat4> pal, rigid;
    if (cloth) rigid.push_back(m.userXform);
    else if (m.skinned) { for (size_t b = 0; b < m.boneNodes.size(); b++) pal.push_back(m.userXform * W[m.boneNodes[b]] * m.geometryToBone[b]); }
    else for (size_t k = 0; k < m.instanceNodes.size(); k++) rigid.push_back(m.userXform * instanceWorld(W, m, k));
    const size_t passes = (m.skinned && !cloth) ? 1 : rigid.size();
    for (size_t pass = 0; pass < passes; pass++)
        for (size_t v = 0; v < m.vertices.size(); v++) {
            const Vertex& vx = cloth ? (*cloth)[v] : m.vertices[v];
            Vec3 p(vx.pos[0], vx.pos[1], vx.pos[2]);
            if (m.skinned && !cloth) {
                Vec3 r(0, 0, 0);
                for (int k = 0; k < 4; k++) if (vx.weights[k] > 0 && vx.bones[k] < pal.size()) r += pal[vx.bones[k]].transformPoint(p) * vx.weights[k];
                out.push_back(r);
            } else out.push_back(rigid[pass].transformPoint(p));
        }
}

static void pick(App& app, const CameraView& cam, float nx, float ny, int& outInstance, int& outMesh) {
    outInstance = -1; outMesh = -1;
    Vec3 o, d;
    mouseRay(cam, nx, ny, o, d);
    float best = 1e30f;
    std::vector<DrawInstance> inst = buildInstances(app);
    std::vector<Vec3> pos;
    std::vector<Mat4> pal;
    for (size_t ii = 0; ii < inst.size(); ii++) {
        if (!inst[ii].nodeWorld) continue;
        for (size_t mi = 0; mi < app.scene.meshes.size(); mi++) {
            const Mesh& m = app.scene.meshes[mi];
            if (!m.visible || m.locked) continue;
            Mat4 top = inst[ii].root * m.userXform;
            pos.resize(m.vertices.size());
            const std::vector<Vertex>* cloth = mi < inst[ii].cloth.size() ? inst[ii].cloth[mi] : nullptr;
            if (cloth && cloth->size() != m.vertices.size()) cloth = nullptr;   // (subdivision changed the mesh)
            const std::vector<Mat4>& W = *inst[ii].nodeWorld;
            std::vector<Mat4> rigid;
            if (cloth) { rigid.push_back(top); }
            else if (m.skinned) {
                pal.clear();
                for (size_t b = 0; b < m.boneNodes.size(); b++) pal.push_back(top * W[m.boneNodes[b]] * m.geometryToBone[b]);
            } else {
                for (size_t k = 0; k < m.instanceNodes.size(); k++) rigid.push_back(top * instanceWorld(W, m, k));
            }
            size_t passes = m.skinned && !cloth ? 1 : rigid.size();
            for (size_t pass = 0; pass < passes; pass++) {
                for (size_t v = 0; v < m.vertices.size(); v++) {
                    const Vertex& vx = cloth ? (*cloth)[v] : m.vertices[v];
                    Vec3 p(vx.pos[0], vx.pos[1], vx.pos[2]);
                    if (m.skinned && !cloth) {
                        Vec3 r(0, 0, 0);
                        for (int k = 0; k < 4; k++) if (vx.weights[k] > 0 && vx.bones[k] < pal.size()) r += pal[vx.bones[k]].transformPoint(p) * vx.weights[k];
                        pos[v] = r;
                    } else pos[v] = rigid[pass].transformPoint(p);
                }
                for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
                    float hit;
                    if (rayTriangle(o, d, pos[m.indices[t]], pos[m.indices[t + 1]], pos[m.indices[t + 2]], hit) && hit < best) {
                        best = hit; outInstance = (int)ii; outMesh = (int)mi; g_pickIndex = t;
                    }
                }
            }
        }
    }
    g_pickDistance = best;
}

// A material dropped on a mesh: onto the slot (part) holding that triangle, or every slot (index < 0, Shift).
static void selectItem(App& app, App::SelKind k, int i);
static void assignDroppedMaterial(App& app, int mi, int mat, int index) {
    Mesh& m = app.scene.meshes[mi];
    bool done = false;
    if (index >= 0)
        for (MeshPart& p : m.parts)
            if ((uint32_t)index >= p.indexStart && (uint32_t)index < p.indexStart + p.indexCount) { p.material = mat; done = true; }
    if (!done) for (MeshPart& p : m.parts) p.material = mat;
    app.selMaterial = mat;
    app.timeJumped = true;
}
static void applyMaterialPreset(Material& m, int p);
extern const char* kMaterialPresets[];
// A preset dropped on an object: the part under the mouse (or all of it) gets a new material made from
// its current one (textures kept) with the preset applied
static void dropPreset(App& app, int mi, int preset, int index) {
    Mesh& m = app.scene.meshes[mi];
    int src = -1;
    if (index >= 0) for (MeshPart& p : m.parts) if ((uint32_t)index >= p.indexStart && (uint32_t)index < p.indexStart + p.indexCount) src = p.material;
    if (src < 0 && !m.parts.empty()) src = m.parts[0].material;
    Material nm = (src >= 0 && src < (int)app.scene.materials.size()) ? app.scene.materials[src] : Material();
    applyMaterialPreset(nm, preset);
    nm.name = m.name + " - " + kMaterialPresets[preset];
    app.scene.materials.push_back(nm);
    assignDroppedMaterial(app, mi, (int)app.scene.materials.size() - 1, index);
}
static float sceneRadius(const App& app) { return std::max(1e-3f, length(app.boundsMax - app.boundsMin) * 0.5f); }
// Lights on the gizmo: a matrix whose Z axis is where the light points, so it can be rotated.
static Vec3 yawPitchDir(float yawDeg, float pitchDeg) {
    float yaw = yawDeg * kPi / 180.0f, pitch = pitchDeg * kPi / 180.0f;
    return normalize(Vec3(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)));
}
static void dirYawPitch(const Vec3& d, float& yawDeg, float& pitchDeg) {
    Vec3 n = normalize(d);
    pitchDeg = std::asin(std::clamp(n.y, -1.0f, 1.0f)) * 180.0f / kPi;
    if (std::fabs(n.y) < 0.9999f) yawDeg = std::atan2(n.x, n.z) * 180.0f / kPi;
}
static Mat4 lightFrame(const Vec3& pos, const Vec3& dir) {
    Vec3 z = normalize(dir);
    Vec3 x = std::fabs(z.y) < 0.99f ? normalize(cross(Vec3(0, 1, 0), z)) : normalize(cross(Vec3(1, 0, 0), z));
    Vec3 y = cross(z, x);
    Mat4 m = Mat4::identity();
    m.m[0][0] = x.x; m.m[1][0] = x.y; m.m[2][0] = x.z;
    m.m[0][1] = y.x; m.m[1][1] = y.y; m.m[2][1] = y.z;
    m.m[0][2] = z.x; m.m[1][2] = z.y; m.m[2][2] = z.z;
    m.m[0][3] = pos.x; m.m[1][3] = pos.y; m.m[2][3] = pos.z;
    return m;
}
static Vec3 frameDir(const Mat4& m) { return Vec3(m.m[0][2], m.m[1][2], m.m[2][2]); }
// Where a light without a position (directional / studio) sits on screen: out from the character.
static Vec3 sunHandlePos(const App& app, const Vec3& pointDir) {
    Vec3 c = (app.stageMin + app.stageMax) * 0.5f;   // steady: doesn't jitter with the animation
    float r = std::max(1e-3f, length(app.stageMax - app.stageMin) * 0.5f);
    return c - normalize(pointDir) * r * 1.3f;
}
static LightSettings* studioLight(App& app, int i) {
    LightSettings* ls[3] = { &app.settings.key, &app.settings.fill, &app.settings.rim };
    return i >= 0 && i < 3 ? ls[i] : nullptr;
}
// Writes the gizmo's light proxy back to the selected light.
static void lightFromGizmo(App& app) {
    Vec3 d = frameDir(app.lightXform);
    if (length(d) < 1e-6f) return;
    // Lights without a position: moving the handle swings the light around the character.
    bool sun = app.selKind == App::SelStudioLight ||
               (app.selKind == App::SelLight && app.selIndex >= 0 && app.selIndex < app.settings.lightCount && app.settings.lights[app.selIndex].type == LightDirectional);
    if (sun) {
        Vec3 p = app.lightXform.translation();
        if (length(p - sunHandlePos(app, d)) > sceneRadius(app) * 1e-3f) {
            Vec3 c = (app.boundsMin + app.boundsMax) * 0.5f;
            if (length(c - p) > 1e-5f) d = c - p;
        }
    }
    if (app.selKind == App::SelLight && app.selIndex >= 0 && app.selIndex < app.settings.lightCount) {
        ExtraLight& l = app.settings.lights[app.selIndex];
        if (l.type != LightDirectional) {
            Vec3 p = app.lightXform.translation();
            l.pos[0] = p.x; l.pos[1] = p.y; l.pos[2] = p.z;
        }
        if (l.type != LightOmni) dirYawPitch(d, l.yaw, l.pitch);
    } else if (app.selKind == App::SelStudioLight) {
        if (LightSettings* ls = studioLight(app, app.selIndex)) dirYawPitch(d * -1.0f, ls->yaw, ls->pitch);   // stored as "towards the light"
    }
}

// 1234567 -> "1,234,567"
static std::string withCommas(unsigned long long v) {
    std::string s = std::to_string(v);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, ",");
    return s;
}
// Vertices in the scene, counting each point once (recounted only when the meshes change).
static size_t sceneVertexCount(const App& app) {
    static size_t key = ~(size_t)0, count = 0;
    size_t k = app.scene.meshes.size();
    for (const Mesh& m : app.scene.meshes) k = k * 31 + m.vertices.size() + (m.deleted ? 7 : 0);
    if (k == key) return count;
    key = k; count = 0;
    for (const Mesh& m : app.scene.meshes) {
        if (m.deleted) continue;
        if (m.controlPoint.size() != m.vertices.size()) { count += m.vertices.size(); continue; }
        std::vector<uint32_t> cp(m.controlPoint.begin(), m.controlPoint.end());
        std::sort(cp.begin(), cp.end());
        count += (size_t)(std::unique(cp.begin(), cp.end()) - cp.begin());
    }
    return count;
}

// The gizmo moves "Xform" while showing it at "Xform * anchor".
static bool selectionMatrices(App& app, Mat4*& xform, Mat4& anchor) {
    switch (app.selKind) {
    case App::SelCharacter:
        xform = &app.modelXform; anchor = translation(app.turntablePivot); return true;
    case App::SelMesh: {
        if (app.selIndex < 0 || app.selIndex >= (int)app.scene.meshes.size()) return false;
        Mesh& m = app.scene.meshes[app.selIndex];
        xform = &m.userXform;
        // Gizmo at the mesh's current (animated) centre, before the user's own offset.
        Vec3 c = m.pivotOffset;
        if (m.skinned && !m.boneNodes.empty()) {
            Vec3 a(0, 0, 0);
            for (int b : m.boneNodes) a += app.nodeWorld[b].translation();
            c += a * (1.0f / m.boneNodes.size());
        } else if (!m.instanceNodes.empty()) {
            c += instanceWorld(app.nodeWorld, m, 0).transformPoint((m.localMin + m.localMax) * 0.5f);
        } else c += app.modelXform.transformPoint(m.pivot);
        anchor = translation(c);
        return true;
    }
    case App::SelExtra: {
        if (app.selIndex < 0 || app.selIndex >= (int)app.scene.extras.size()) return false;
        Scene::ExtraChar& e = app.scene.extras[app.selIndex];
        xform = &e.xform;
        // gizmo at the character's feet, under its middle (its rest pose, before the move)
        Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
        Mat4 inv = inverse(e.xform);
        for (int i = 0; i < e.nodeCount; i++) { Vec3 q = inv.transformPoint(app.nodeWorld[e.nodeOffset + i].translation()); mn = vmin(mn, q); mx = vmax(mx, q); }
        anchor = translation(e.nodeCount > 0 ? Vec3((mn.x + mx.x) * 0.5f, mn.y, (mn.z + mx.z) * 0.5f) : Vec3(0, 0, 0));
        return true;
    }
    case App::SelSnapshot:
        if (app.selIndex < 0 || app.selIndex >= (int)app.snapshots.size()) return false;
        xform = &app.snapshots[app.selIndex].root; anchor = translation(app.snapshots[app.selIndex].center); return true;
    case App::SelCollider:
        if (app.selIndex < 0 || app.selIndex >= (int)app.colliders.size()) return false;
        if (app.colliders[app.selIndex].linkedMesh >= 0) return false;   // move its mesh instead
        xform = &app.colliders[app.selIndex].xform; anchor = Mat4::identity(); return true;
    case App::SelGroup: {
        // The gizmo sits at the middle of the members; moving it moves all of them (see applyGroupDelta).
        if (app.selIndex < 0 || app.selIndex >= (int)app.groups.size()) return false;
        App::Group& g = app.groups[app.selIndex];
        Vec3 c(0, 0, 0);
        int n = 0;
        for (int m : g.members) {
            App::SelKind k = g.kind == App::GroupMeshes ? App::SelMesh : g.kind == App::GroupLights ? App::SelLight :
                             g.kind == App::GroupColliders ? App::SelCollider : g.kind == App::GroupSnapshots ? App::SelSnapshot : App::SelNone;
            if (k == App::SelNone) return false;
            App::SelKind sk = app.selKind; int si = app.selIndex;
            app.selKind = k; app.selIndex = m;
            Mat4* x = nullptr; Mat4 a;
            bool ok = selectionMatrices(app, x, a);
            app.selKind = sk; app.selIndex = si;
            if (ok) { c += (*x * a).translation(); n++; }
        }
        if (n == 0) return false;
        app.groupXform = translation(c * (1.0f / n));
        xform = &app.groupXform; anchor = Mat4::identity(); return true;
    }
    case App::SelLight: {
        if (app.selIndex < 0 || app.selIndex >= app.settings.lightCount) return false;
        const ExtraLight& l = app.settings.lights[app.selIndex];
        Vec3 d = yawPitchDir(l.yaw, l.pitch);
        Vec3 p = l.type == LightDirectional ? sunHandlePos(app, d) : Vec3(l.pos[0], l.pos[1], l.pos[2]);
        app.lightXform = lightFrame(p, d);
        xform = &app.lightXform; anchor = Mat4::identity(); return true;
    }
    case App::SelStudioLight: {
        LightSettings* ls = studioLight(app, app.selIndex);
        if (!ls) return false;
        Vec3 d = yawPitchDir(ls->yaw, ls->pitch) * -1.0f;   // points at the character
        app.lightXform = lightFrame(sunHandlePos(app, d), d);
        xform = &app.lightXform; anchor = Mat4::identity(); return true;
    }
    default: return false;
    }
}
static void toGL(const Mat4& m, float* out);
static Mat4 fromGL(const float* in);
static void showToast(App& app, const std::string& text);
// ---------------------------------------------------------------------------
// Keyframed attributes. A channel id is "<object>.<attribute>":
//   cam (the view camera): tx ty tz (where it looks) yaw pitch dist focal focus
//   char / mesh:<i> / extra:<k> (move / turn / scale): tx ty tz rx ry rz sx sy sz
//   studio:<0 key, 1 fill, 2 rim>: yaw pitch intensity softness
//   light:<i> (added lights): tx ty tz yaw pitch intensity range cone r g b
// ---------------------------------------------------------------------------
static Mat4* chanMatrix(App& app, const std::string& obj) {
    if (obj == "char") return &app.modelXform;
    if (obj.rfind("mesh:", 0) == 0) { int i = atoi(obj.c_str() + 5); if (i >= 0 && i < (int)app.scene.meshes.size() && app.scene.meshes[i].attachKeys.empty()) return &app.scene.meshes[i].userXform; return nullptr; }
    if (obj.rfind("extra:", 0) == 0) { int i = atoi(obj.c_str() + 6); if (i >= 0 && i < (int)app.scene.extras.size()) return &app.scene.extras[i].xform; return nullptr; }
    if (obj.rfind("ctrl:", 0) == 0) { int i = atoi(obj.c_str() + 5); if (i >= 0 && i < (int)g_rig.controls.size()) return &g_rig.controls[i].local; return nullptr; }
    return nullptr;
}
static int trsIndex(const std::string& a) {
    static const char* n[9] = { "tx", "ty", "tz", "rx", "ry", "rz", "sx", "sy", "sz" };
    for (int i = 0; i < 9; i++) if (a == n[i]) return i;
    return -1;
}
static void splitChan(const std::string& id, std::string& obj, std::string& attr) {
    size_t d = id.rfind('.');
    obj = d == std::string::npos ? id : id.substr(0, d);
    attr = d == std::string::npos ? std::string() : id.substr(d + 1);
}
static void matrixTRS(const Mat4& m, float trs[9]) {
    float g[16];
    toGL(m, g);
    ImGuizmo::DecomposeMatrixToComponents(g, trs, trs + 3, trs + 6);
}
static Mat4 trsMatrix(const float trs[9]) {
    float g[16];
    ImGuizmo::RecomposeMatrixFromComponents(trs, trs + 3, trs + 6, g);
    return fromGL(g);
}
static float* chanFloat(App& app, const std::string& obj, const std::string& a) {
    RenderSettings& s = app.settings;
    if (obj == "cam" || obj.rfind("ucam:", 0) == 0) {
        OrbitCamera* cp = &app.perspOrbit;
        if (obj != "cam") { int i = atoi(obj.c_str() + 5); if (i < 0 || i >= (int)app.userCameras.size()) return nullptr; cp = &app.userCameras[i].orbit; }
        OrbitCamera& c = *cp;
        if (a == "tx") return &c.target.x; if (a == "ty") return &c.target.y; if (a == "tz") return &c.target.z;
        if (a == "yaw") return &c.yaw; if (a == "pitch") return &c.pitch; if (a == "dist") return &c.distance;
        if (a == "focal") return &c.focalLength; if (a == "focus") return &s.focusDistance;
        if (a == "shake") return &app.camShake;
        return nullptr;
    }
    if (obj.rfind("ctrl:", 0) == 0) {   // Rig Builder attributes (the transform is a matrix channel)
        int i = atoi(obj.c_str() + 5);
        if (i < 0 || i >= (int)g_rig.controls.size()) return nullptr;
        if ((int)g_rigX.size() < (int)g_rig.controls.size()) g_rigX.resize(g_rig.controls.size());
        if (a == "ikfk") return &g_rigX[i].ikfk;
        if (a == "space") return &g_rigX[i].space;
        if (a == "roll") return &g_rigX[i].roll;
        return nullptr;
    }
    if (obj.rfind("studio:", 0) == 0) {
        LightSettings* l = studioLight(app, atoi(obj.c_str() + 7));
        if (!l) return nullptr;
        if (a == "yaw") return &l->yaw; if (a == "pitch") return &l->pitch; if (a == "intensity") return &l->intensity; if (a == "softness") return &l->softness;
        return nullptr;
    }
    if (obj.rfind("light:", 0) == 0) {
        int i = atoi(obj.c_str() + 6);
        if (i < 0 || i >= s.lightCount) return nullptr;
        ExtraLight& l = s.lights[i];
        if (a == "tx") return &l.pos[0]; if (a == "ty") return &l.pos[1]; if (a == "tz") return &l.pos[2];
        if (a == "yaw") return &l.yaw; if (a == "pitch") return &l.pitch; if (a == "intensity") return &l.intensity;
        if (a == "range") return &l.range; if (a == "cone") return &l.spotAngle;
        if (a == "r") return &l.color[0]; if (a == "g") return &l.color[1]; if (a == "b") return &l.color[2];
    }
    return nullptr;
}
static bool chanGet(App& app, const std::string& id, float& v) {
    std::string obj, a; splitChan(id, obj, a);
    if (Mat4* m = chanMatrix(app, obj)) { int k = trsIndex(a); if (k >= 0) { float trs[9]; matrixTRS(*m, trs); v = trs[k]; return true; } }
    if (float* f = chanFloat(app, obj, a)) { v = *f; return true; }
    return false;
}
// Channels of the selection: (id, label). Nothing selected: the view camera.
struct ChanInfo { std::string id; const char* label; };
static std::string selChanObject(const App& app) {
    if (g_rig.sel >= 0 && g_rig.sel < (int)g_rig.controls.size()) return "ctrl:" + std::to_string(g_rig.sel);
    switch (app.selKind) {
    case App::SelCharacter: return "char";
    case App::SelMesh: return "mesh:" + std::to_string(app.selIndex);
    case App::SelExtra: return "extra:" + std::to_string(app.selIndex);
    case App::SelStudioLight: return "studio:" + std::to_string(app.selIndex);
    case App::SelLight: return "light:" + std::to_string(app.selIndex);
    case App::SelCamera: if (app.selIndex >= 0 && app.selIndex < (int)app.userCameras.size()) return "ucam:" + std::to_string(app.selIndex); return "cam";
    case App::SelNone: return "cam";
    default: return "";
    }
}
static std::vector<ChanInfo> objectChannels(const std::string& obj) {
    std::vector<ChanInfo> c;
    auto add = [&](const char* a, const char* l) { c.push_back({ obj + "." + a, l }); };
    if (obj.rfind("ucam:", 0) == 0) { add("tx", "Aim X"); add("ty", "Aim Y"); add("tz", "Aim Z"); add("yaw", "Orbit"); add("pitch", "Tilt"); add("dist", "Distance"); add("focal", "Lens (mm)"); }
    else if (obj == "cam") { add("tx", "Aim X"); add("ty", "Aim Y"); add("tz", "Aim Z"); add("yaw", "Orbit"); add("pitch", "Tilt"); add("dist", "Distance"); add("focal", "Lens (mm)"); add("focus", "Focus distance"); add("shake", "Shake"); }
    else if (obj == "char" || obj.rfind("mesh:", 0) == 0 || obj.rfind("extra:", 0) == 0 || obj.rfind("ctrl:", 0) == 0) {
        add("tx", "Translate X"); add("ty", "Translate Y"); add("tz", "Translate Z");
        add("rx", "Rotate X"); add("ry", "Rotate Y"); add("rz", "Rotate Z");
        add("sx", "Scale X"); add("sy", "Scale Y"); add("sz", "Scale Z");
        if (obj.rfind("ctrl:", 0) == 0) {
            int i = atoi(obj.c_str() + 5);
            if (i >= 0 && i < (int)g_rigX.size()) {
                if (g_rigX[i].kind == 1 || g_rigX[i].kind == 8) add("ikfk", "IK / FK");
                if (g_rigX[i].spaces[1] != -1 || g_rigX[i].spaces[2] != -1) add("space", "Space");
                if (g_rigX[i].kind == 8) add("roll", "Foot roll");
            }
        }
    } else if (obj.rfind("studio:", 0) == 0) { add("intensity", "Intensity"); add("yaw", "Turn"); add("pitch", "Height"); add("softness", "Softness"); }
    else if (obj.rfind("light:", 0) == 0) {
        add("tx", "Position X"); add("ty", "Position Y"); add("tz", "Position Z"); add("intensity", "Intensity"); add("yaw", "Turn"); add("pitch", "Tilt");
        add("range", "Range"); add("cone", "Cone"); add("r", "Colour R"); add("g", "Colour G"); add("b", "Colour B");
    }
    return c;
}
static std::string chanLabel(const std::string& id) {
    std::string obj, a; splitChan(id, obj, a);
    for (const ChanInfo& c : objectChannels(obj)) if (c.id == id) return c.label;
    return a;
}
// What the curves last put there: a different value means you changed it (auto-key, or held until the frame changes)
static float unwrapNear(float v, float ref) {   // rotations: the same angle closest to ref (no 360 flips)
    while (v - ref > 180.0f) v -= 360.0f;
    while (v - ref < -180.0f) v += 360.0f;
    return v;
}
static double keyFrameTime(const App& app, double t) { const double fps = std::max(1.0, app.scene.fps); return std::round(t * fps) / fps; }
static void updateKeyRange(App& app) {
    double last = 0;
    for (auto& kv : app.curves) if (!kv.second.keys.empty()) last = std::max(last, kv.second.keys.back().t);
    // a still scene with keys gets 5 seconds to work in; keys past the clip's end lengthen the timeline
    app.scene.keyRange = app.curves.empty() ? 0.0 : std::max(last, app.scene.clips.empty() && !app.scene.sequenceOn ? 5.0 : 0.0);
}
static void setKey(App& app, const std::string& id, double t) {
    float v;
    if (!chanGet(app, id, v)) return;
    std::string obj, a; splitChan(id, obj, a);
    Curve& c = app.curves[id];
    int k = trsIndex(a);
    if (k >= 3 && k < 6 && chanMatrix(app, obj)) {   // rotations: unwrap next to the neighbouring key
        float ref = c.keys.empty() ? v : c.eval(t);
        auto it = g_keyApplied.find(id);
        if (it != g_keyApplied.end()) ref = it->second;
        v = unwrapNear(v, ref);
    }
    c.setKey(keyFrameTime(app, t), v);
    g_keyApplied[id] = v;
    g_keyDirty = true;
    updateKeyRange(app);
}
static void keyObject(App& app, const std::string& obj, int which /* -1 all, 0 t, 1 r, 2 s */) {
    const double t = app.time;
    int n = 0;
    for (const ChanInfo& c : objectChannels(obj)) {
        std::string o, a; splitChan(c.id, o, a);
        int k = trsIndex(a);
        if (which >= 0 && (k < 0 || k / 3 != which)) continue;
        float v;
        if (!chanGet(app, c.id, v)) continue;
        setKey(app, c.id, t); n++;
    }
    if (Mat4* m = chanMatrix(app, obj)) g_keyAppliedM[obj] = *m;
    if (n) showToast(app, "Key set at frame " + std::to_string(frameOf(app, t)));
    else showToast(app, "Nothing to key here (select an object, a light, or nothing for the camera)");
}
static bool objectHasKeys(const App& app, const std::string& obj) {
    for (auto& kv : app.curves) if (kv.first.compare(0, obj.size() + 1, obj + ".") == 0 && !kv.second.keys.empty()) return true;
    return false;
}
static void evalKeys(App& app, double t) {
    if (app.curves.empty()) return;
    const bool sameTime = std::fabs(t - g_keyTime) < 1e-9 && !g_keyDirty;
    // Objects driven by curves: group per matrix
    std::map<std::string, std::vector<std::pair<int, const Curve*>>> mats;
    for (auto& kv : app.curves) {
        if (kv.second.keys.empty()) continue;
        std::string obj, a; splitChan(kv.first, obj, a);
        if (Mat4* m = chanMatrix(app, obj)) {
            int k = trsIndex(a);
            (void)m;
            if (k >= 0) { mats[obj].push_back({ k, &kv.second }); continue; }   // (else: a plain attribute on it, like IK / FK)
        }
        float* f = chanFloat(app, obj, a);
        if (!f) continue;
        auto ap = g_keyApplied.find(kv.first);
        if (sameTime) {   // your edit since: auto-key it, or leave it until the frame changes
            if (app.autoKey && ap != g_keyApplied.end() && std::fabs(*f - ap->second) > 1e-6f) {
                kv.second.setKey(keyFrameTime(app, t), *f);
                ap->second = *f;
                updateKeyRange(app);
            }
            continue;
        }
        *f = kv.second.eval(t);
        g_keyApplied[kv.first] = *f;
    }
    for (auto& mo : mats) {
        Mat4* m = chanMatrix(app, mo.first);
        auto ap = g_keyAppliedM.find(mo.first);
        if (sameTime) {
            if (app.autoKey && ap != g_keyAppliedM.end() && std::memcmp(&ap->second, m, sizeof(Mat4)) != 0) {
                float trs[9]; matrixTRS(*m, trs);
                for (auto& kc : mo.second) {
                    std::string id = mo.first + "." + std::string("tx\0ty\0tz\0rx\0ry\0rz\0sx\0sy\0sz" + kc.first * 3);
                    float v = trs[kc.first];
                    if (kc.first >= 3 && kc.first < 6) v = unwrapNear(v, kc.second->eval(t));
                    const_cast<Curve*>(kc.second)->setKey(keyFrameTime(app, t), v);
                }
                ap->second = *m;
                updateKeyRange(app);
            }
            continue;
        }
        float trs[9]; matrixTRS(*m, trs);
        if (ap != g_keyAppliedM.end()) {   // keep unkeyed rotations continuous with what we last set
            float old[9]; matrixTRS(ap->second, old);
            for (int k = 3; k < 6; k++) trs[k] = unwrapNear(trs[k], old[k]);
        }
        for (auto& kc : mo.second) trs[kc.first] = kc.second->eval(t);
        *m = trsMatrix(trs);
        g_keyAppliedM[mo.first] = *m;
    }
    if (!sameTime) app.timeJumped = true;
    g_keyTime = t;
    g_keyDirty = false;
}

// Box / Ctrl / Shift selection of several items: the gizmo moves the clicked one, the rest follow.
static void applyMultiDelta(App& app, const Mat4& delta) {
    if (app.multi.size() < 2) return;
    static const App::SelKind kindSel[5] = { App::SelMesh, App::SelLight, App::SelCollider, App::SelSnapshot, App::SelCamera };
    if (app.multiKind < 0 || app.multiKind > 3 || kindSel[app.multiKind] != app.selKind) return;
    for (int m : app.multi) {
        if (m == app.selIndex) continue;
        switch (app.multiKind) {
        case App::GroupMeshes: if (m >= 0 && m < (int)app.scene.meshes.size()) app.scene.meshes[m].userXform = delta * app.scene.meshes[m].userXform; break;
        case App::GroupColliders: if (m >= 0 && m < (int)app.colliders.size() && app.colliders[m].linkedMesh < 0) app.colliders[m].xform = delta * app.colliders[m].xform; break;
        case App::GroupSnapshots: if (m >= 0 && m < (int)app.snapshots.size()) app.snapshots[m].root = delta * app.snapshots[m].root; break;
        case App::GroupLights:
            if (m >= 0 && m < app.settings.lightCount) {
                ExtraLight& l = app.settings.lights[m];
                Vec3 p = delta.transformPoint(Vec3(l.pos[0], l.pos[1], l.pos[2]));
                l.pos[0] = p.x; l.pos[1] = p.y; l.pos[2] = p.z;
            }
            break;
        }
    }
}
// Moves every member of the selected group by "delta" (a world-space change from the gizmo).
static void applyGroupDelta(App& app, const Mat4& delta) {
    if (app.selKind != App::SelGroup || app.selIndex < 0 || app.selIndex >= (int)app.groups.size()) return;
    App::Group& g = app.groups[app.selIndex];
    for (int m : g.members) {
        switch (g.kind) {
        case App::GroupMeshes: if (m >= 0 && m < (int)app.scene.meshes.size()) app.scene.meshes[m].userXform = delta * app.scene.meshes[m].userXform; break;
        case App::GroupColliders: if (m >= 0 && m < (int)app.colliders.size() && app.colliders[m].linkedMesh < 0) app.colliders[m].xform = delta * app.colliders[m].xform; break;
        case App::GroupSnapshots: if (m >= 0 && m < (int)app.snapshots.size()) app.snapshots[m].root = delta * app.snapshots[m].root; break;
        case App::GroupLights:
            if (m >= 0 && m < app.settings.lightCount) {
                ExtraLight& l = app.settings.lights[m];
                Vec3 p = delta.transformPoint(Vec3(l.pos[0], l.pos[1], l.pos[2]));
                l.pos[0] = p.x; l.pos[1] = p.y; l.pos[2] = p.z;
            }
            break;
        default: break;
        }
    }
}

// An item was deleted: drop it from groups and shift the indices after it.
static void groupsItemRemoved(App& app, int kind, int index) {
    for (App::Group& g : app.groups) {
        if (g.kind != kind) continue;
        std::vector<int> keep;
        for (int m : g.members) if (m != index) keep.push_back(m > index ? m - 1 : m);
        g.members.swap(keep);
    }
    app.multi.clear();
}

static void toGL(const Mat4& m, float* out) { for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) out[c * 4 + r] = m.m[r][c]; }
static Mat4 fromGL(const float* in) { Mat4 m; for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) m.m[r][c] = in[c * 4 + r]; return m; }

// ============================================================================
// Presets
// ============================================================================
// Presets change the look only: quality, joints and grid choices are kept.
static void presetBase(RenderSettings& s) {
    RenderSettings d;
    d.msaa = s.msaa; d.shadowSize = s.shadowSize; d.backfaceCulling = s.backfaceCulling;
    d.showJoints = s.showJoints; d.jointsXRay = s.jointsXRay; d.jointSize = s.jointSize; d.grid = s.grid; d.gridOpacity = s.gridOpacity; d.gridReach = s.gridReach;
    // The floor, clay and texture switches are yours: presets don't flip them (only Reel turns them on).
    d.floorStyle = s.floorStyle; d.clay = s.clay; d.textures = s.textures;
    d.atmosphere = s.atmosphere; d.floorPool = s.floorPool; d.floorLines = s.floorLines; d.floorTile = s.floorTile;
    // Lights you added, the HDRI, ray tracing and display choices are kept too.
    std::memcpy(d.lights, s.lights, sizeof(d.lights)); d.lightCount = s.lightCount;
    d.hdri = s.hdri; d.hdriIntensity = s.hdriIntensity; d.hdriRotation = s.hdriRotation; d.hdriBackground = s.hdriBackground;
    d.hdriBlur = s.hdriBlur; std::memcpy(d.hdriName, s.hdriName, sizeof(d.hdriName));
    d.rayTraced = s.rayTraced; d.rtBounces = s.rtBounces; d.rtMaxSamples = s.rtMaxSamples; d.rtScale = s.rtScale; d.rtRenderSamples = s.rtRenderSamples;
    d.wireframe = s.wireframe; std::memcpy(d.wireColor, s.wireColor, sizeof(d.wireColor)); d.wireOpacity = s.wireOpacity; d.wireInRenders = s.wireInRenders;
    d.smear = s.smear; d.smearStrength = s.smearStrength; d.smearThreshold = s.smearThreshold; d.smearJagged = s.smearJagged; d.smearDensity = s.smearDensity; d.smearLength = s.smearLength;
    d.skyLighting = s.skyLighting; d.gridOpacity = s.gridOpacity; d.gridReach = s.gridReach;
    d.clayRoughness = s.clayRoughness; std::memcpy(d.clayColor, s.clayColor, sizeof(d.clayColor));
    s = d;
}
// Studio: the neutral defaults (dark studio, three-point light).
static void presetStudio(RenderSettings& s) { presetBase(s); s.key.intensity = 1.3f; }   // a gentler key
// Dramatic: dark and contrasty - strong low key and rim, very little fill.
static void presetDramatic(RenderSettings& s) {
    presetBase(s);
    s.key = { 75, 30, 3.4f, { 1.0f, 0.95f, 0.88f } };
    s.fill.intensity = 0.15f;
    s.rim.intensity = 3.0f;
    s.ambient = 0.35f;
    s.floorColor[0] = s.floorColor[1] = s.floorColor[2] = 0.24f;
}
// Soft: bright and soft - low contrast, soft shadows on light grey.
static void presetSoft(RenderSettings& s) {
    presetBase(s);
    s.key.intensity = 2.0f;
    s.key.pitch = 60;
    s.key.softness = 10.0f;
    s.ambient = 1.0f;
    applyBackgroundPreset(s, 1);
}
// Game-reel look: a lit grid floor fading into a navy studio (Clay is a separate switch).
static void presetReel(RenderSettings& s) {
    presetBase(s);
    s.mode = 0;
    s.floorStyle = 1;
    s.grid = false;
    applyBackgroundPreset(s, 3);
    s.floorColor[0] = 0.05f; s.floorColor[1] = 0.075f; s.floorColor[2] = 0.13f;   // dark navy
    s.key = { 20, 55, 2.6f, { 1.0f, 0.97f, 0.93f } };
    s.fill = { -80, 15, 0.5f, { 0.6f, 0.7f, 0.9f } };
    s.rim = { 175, 30, 2.8f, { 0.75f, 0.85f, 1.0f } };
    s.skyColor[0] = 0.35f; s.skyColor[1] = 0.45f; s.skyColor[2] = 0.60f;
    s.groundColor[0] = 0.25f; s.groundColor[1] = 0.27f; s.groundColor[2] = 0.30f;
    s.ambient = 0.55f;
    s.key.softness = 4.0f;
}
static void presetAnime(RenderSettings& s) {
    presetBase(s);
    s.mode = 1;
    s.key = { 35, 40, 1.0f, { 1.0f, 0.98f, 0.95f } };
    s.rim = { 160, 30, 1.0f, { 1.0f, 1.0f, 1.0f } };
    s.ambient = 0.8f;
    s.bgTop[0] = 0.55f; s.bgTop[1] = 0.70f; s.bgTop[2] = 0.90f;
    s.bgBottom[0] = 0.92f; s.bgBottom[1] = 0.88f; s.bgBottom[2] = 0.85f;
    s.vignette = 0.0f;
    s.bgPreset = 4;
    s.floorColor[0] = 0.85f; s.floorColor[1] = 0.82f; s.floorColor[2] = 0.80f;
}

static bool mirrorBallShown(const App& app);
static void setMirrorBall(App& app, bool on);
// Background preset + a floor colour that sits in it (the floor hazes into the background).
static void setBackground(RenderSettings& s, int preset) {
    static int floorBefore = -1;   // the floor setting from before Studio (the backdrop mesh is the floor there)
    if (preset == 5 && s.bgPreset != 5) { floorBefore = s.floorStyle; s.floorStyle = 0; }
    else if (preset != 5 && s.bgPreset == 5 && floorBefore >= 0) s.floorStyle = floorBefore;
    applyBackgroundPreset(s, preset);
    const float floors[4][3] = { { 0.30f, 0.30f, 0.31f }, { 0.60f, 0.61f, 0.64f }, { 0.72f, 0.715f, 0.70f }, { 0.19f, 0.225f, 0.285f } };   // navy: a navy floor (the bottom colour)
    if (preset >= 0 && preset < 4) for (int i = 0; i < 3; i++) s.floorColor[i] = floors[preset][i];
    if (preset == 3) s.floorStyle = 1;   // the reel look is a floor fading into navy
}

// ============================================================================
// Undo / redo
// ============================================================================
// Every frame the editable state (transforms, visibility, materials, look, physics settings,
// snapshots, colliders, saved cameras) is written into a small byte buffer - a few KB. When it
// differs from the last one and no mouse button / widget is held, the old buffer goes on the
// undo stack. A whole slider drag is therefore one step. Snapshot poses are shared pointers,
// never copied. 200 steps of a typical scene is well under 2 MB.
struct Archive {
    bool load = false;
    std::vector<uint8_t>* buf = nullptr;
    std::vector<std::shared_ptr<const App::SnapData>>* refs = nullptr;
    size_t pos = 0, refPos = 0;
    void raw(void* p, size_t n) {
        if (load) { if (pos + n <= buf->size() && n) std::memcpy(p, buf->data() + pos, n); pos += n; }
        else { const uint8_t* b = (const uint8_t*)p; buf->insert(buf->end(), b, b + n); }
    }
    template <class T> void pod(T& v) { static_assert(std::is_trivially_copyable<T>::value, "pod"); raw(&v, sizeof(T)); }
    void str(std::string& s) { uint32_t n = (uint32_t)s.size(); pod(n); if (load) s.resize(n); if (n) raw(&s[0], n); }
    template <class T, class F> void vec(std::vector<T>& v, F f) { uint32_t n = (uint32_t)v.size(); pod(n); if (load) v.resize(n); for (T& e : v) f(e); }
    void ref(std::shared_ptr<const App::SnapData>& p) {
        uint64_t id = (uint64_t)(uintptr_t)p.get();
        pod(id);
        if (load) p = refPos < refs->size() ? (*refs)[refPos++] : nullptr;
        else refs->push_back(p);
    }
};

static void visitMaterial(Archive& ar, Material& m) {
    ar.str(m.name);
    ar.pod(m.baseColor); ar.pod(m.roughness); ar.pod(m.metallic); ar.pod(m.specular); ar.pod(m.texture); ar.pod(m.tex);
    ar.pod(m.useTexture); ar.pod(m.alphaCutout); ar.pod(m.doubleSided); ar.pod(m.normalStrength); ar.pod(m.normalFlipY);
    ar.pod(m.aoStrength); ar.pod(m.emissive); ar.pod(m.emissiveStrength); ar.pod(m.coat); ar.pod(m.coatRoughness);
    ar.pod(m.subsurface); ar.pod(m.subsurfaceColor); ar.pod(m.subsurfaceRadius);
    ar.pod(m.shading); ar.pod(m.hairShift); ar.pod(m.hairShift2); ar.pod(m.hairSecondary); ar.pod(m.hairDirection);
    ar.pod(m.shStrands); ar.pod(m.shGroove); ar.pod(m.shShine); ar.pod(m.shShineSharp); ar.pod(m.shShineColor);
    ar.pod(m.shCut); ar.pod(m.shCutVariation); ar.pod(m.shCutPointy); ar.pod(m.shGradient); ar.pod(m.shRootColor);
    ar.pod(m.shTipColor); ar.pod(m.shGradientPos); ar.pod(m.shGradientSoft); ar.pod(m.shColorVariation); ar.pod(m.shFlipV);
    ar.pod(m.preset); ar.pod(m.fresnel); ar.pod(m.fresnelColor); ar.pod(m.fresnelPower); ar.pod(m.alphaThreshold); ar.pod(m.alphaToCoverage);
    ar.pod(m.sheen); ar.pod(m.sheenColor); ar.pod(m.sheenRoughness); ar.pod(m.thinFilm); ar.pod(m.thinFilmThickness); ar.pod(m.thinFilmIOR);
    ar.pod(m.anisoAngle); ar.pod(m.opacity); ar.pod(m.emitLight);
    ar.pod(m.translucency); ar.pod(m.translucencyColor); ar.pod(m.translucencyDepth);
    }

static void roleFlags(Mesh& m);
struct Archive;
static void rbVisit(App& app, Archive& ar);
static void rbWriteOps(App& app, FILE* f, const std::function<std::string(const std::string&)>& ref);
static void rbReadJoint(App& app, const std::string& v);
static void g_rbResetAdded();
static void visitState(App& app, Archive& ar) {
    ar.pod(app.modelXform);
    uint32_t meshCount = (uint32_t)app.scene.meshes.size();
    ar.pod(meshCount);
    if (meshCount > app.scene.meshes.size()) return;
    // An older step with fewer meshes (before shapes / props were added): the newer ones weren't there yet
    if (ar.load) for (size_t i = meshCount; i < app.scene.meshes.size(); i++) app.scene.meshes[i].deleted = true;
    ar.pod(app.turntablePivot);
    for (uint32_t mi = 0; mi < meshCount; mi++) {
        Mesh& m = app.scene.meshes[mi];
        ar.pod(m.userXform); ar.pod(m.visible); ar.pod(m.deleted); ar.pod(m.locked); ar.pod(m.pivotOffset); ar.pod(m.subdivLevel); ar.pod(m.subdivMode);
        ar.vec(m.attachKeys, [&](Mesh::AttachKey& k) { ar.pod(k.frame); ar.pod(k.node); ar.pod(k.offset); });
        if (ar.load) m.attachValid = false;
        ar.pod(m.outlineMode); ar.pod(m.outlineColor); ar.pod(m.outlineWidth);
        uint32_t np = (uint32_t)m.parts.size();   // (modeling can change how many parts a mesh has)
        ar.pod(np);
        for (uint32_t k = 0; k < np; k++) { int mat = k < m.parts.size() ? m.parts[k].material : 0; ar.pod(mat); if (ar.load && k < m.parts.size()) m.parts[k].material = mat; }
    }
    {   // materials: an older step may have fewer (props added since) - those stay
        uint32_t n = (uint32_t)app.scene.materials.size();
        ar.pod(n);
        if (ar.load && n > app.scene.materials.size()) app.scene.materials.resize(n);
        for (uint32_t i = 0; i < n; i++) visitMaterial(ar, app.scene.materials[i]);
    }
    ar.pod(app.settings);
    ar.pod(app.physics.settings);
    {
        uint32_t n = (uint32_t)app.physics.clothMeshes.size();
        ar.pod(n);
        if (ar.load && n > app.physics.clothMeshes.size()) app.physics.clothMeshes.resize(n);
        for (uint32_t i = 0; i < n; i++) ar.pod(app.physics.clothMeshes[i]);
    }
    ar.vec(app.snapshots, [&](App::Snapshot& s) {
        ar.str(s.name); ar.ref(s.data); ar.pod(s.root); ar.pod(s.center); ar.pod(s.bmin); ar.pod(s.bmax); ar.pod(s.visible);
    });
    ar.vec(app.colliders, [&](App::Collider& c) {
        ar.str(c.name); ar.pod(c.shape); ar.pod(c.xform); ar.pod(c.radius); ar.pod(c.halfLength);
        ar.pod(c.linkedMesh); ar.pod(c.localCenter); ar.pod(c.enabled);
    });
    ar.vec(app.userCameras, [&](App::UserCamera& c) { ar.str(c.name); ar.pod(c.orbit); });
    ar.vec(app.groups, [&](App::Group& g) { ar.str(g.name); ar.pod(g.kind); ar.pod(g.open); ar.vec(g.members, [&](int& m) { ar.pod(m); }); });
    {   // sequencer tracks (main character, then each added one)
        auto seq = [&](Scene& sc) {
            ar.pod(sc.sequenceOn);
            ar.vec(sc.sequence, [&](Scene::SeqItem& it) { ar.pod(it.clip); ar.pod(it.trimIn); ar.pod(it.trimOut); ar.pod(it.blend); ar.pod(it.speed); ar.pod(it.loops); ar.pod(it.matchRoot); });
        };
        seq(app.scene);
        uint32_t n = (uint32_t)app.scene.extras.size();
        ar.pod(n);
        for (uint32_t i = 0; i < n; i++) {
            if (i < app.scene.extras.size() && app.scene.extras[i].scene) seq(*app.scene.extras[i].scene);
            else { Scene dummy; seq(dummy); }
        }
    }
    {   // added characters: where they stand (the files themselves come back from the scene's ops)
        uint32_t n = (uint32_t)app.scene.extras.size();
        ar.pod(n);
        for (uint32_t i = 0; i < n; i++) {
            Mat4 x = i < app.scene.extras.size() ? app.scene.extras[i].xform : Mat4::identity();
            bool removed = i < app.scene.extras.size() ? app.scene.extras[i].removed : false;
            ar.pod(x); ar.pod(removed);
            if (ar.load && i < app.scene.extras.size()) { app.scene.extras[i].xform = x; app.scene.extras[i].removed = removed; }
        }
    }
    {   // sequencer v2 (0.15): where each clip sits on the track, and the track's length. Older files stop before
        // this, so their clips get laid out one after another as before.
        uint32_t tag = ar.load ? 0u : 0x32514553u;   // "SEQ2"
        ar.pod(tag);
        auto seq2 = [&](Scene& sc) {
            ar.pod(sc.sequenceRange);
            uint32_t n = (uint32_t)sc.sequence.size();
            ar.pod(n);
            for (uint32_t i = 0; i < n; i++) { double st = i < sc.sequence.size() ? sc.sequence[i].start : -1; ar.pod(st); if (ar.load && i < sc.sequence.size()) sc.sequence[i].start = st; }
        };
        auto legacy = [](Scene& sc) { sc.sequenceRange = 0; for (auto& it : sc.sequence) it.start = -1; };
        if (ar.load && tag != 0x32514553u) {
            legacy(app.scene);
            for (auto& e : app.scene.extras) if (e.scene) legacy(*e.scene);
        } else {
            seq2(app.scene);
            uint32_t n = (uint32_t)app.scene.extras.size();
            ar.pod(n);
            for (uint32_t i = 0; i < n; i++) {
                if (i < app.scene.extras.size() && app.scene.extras[i].scene) seq2(*app.scene.extras[i].scene);
                else { Scene dummy; seq2(dummy); }
            }
        }
    }
    {   // keyed attributes (0.16)
        uint32_t tag = ar.load ? 0u : 0x3259454Bu;   // "KEY2" (0.17: weights); "KEY1" (0.16) is read too
        ar.pod(tag);
        if (ar.load && tag == 0x3159454Bu) {
            ar.pod(app.autoKey);
            uint32_t n = 0; ar.pod(n);
            CurveSet cs;
            for (uint32_t i = 0; i < n; i++) {
                std::string id; std::vector<KeyV1> old;
                ar.str(id);
                ar.vec(old, [&](KeyV1& k) { ar.pod(k); });
                Curve& c = cs[id];
                for (const KeyV1& o : old) { Key k; k.t = o.t; k.v = o.v; k.tangent = o.tangent; k.inSlope = o.inSlope; k.outSlope = o.outSlope; c.keys.push_back(k); }
                c.update();
            }
            app.curves.swap(cs);
        } else if (ar.load && tag != 0x3259454Bu) app.curves.clear();
        else {
            ar.pod(app.autoKey);
            uint32_t n = (uint32_t)app.curves.size();
            ar.pod(n);
            if (ar.load) {
                CurveSet cs;
                for (uint32_t i = 0; i < n; i++) {
                    std::string id; std::vector<Key> keys; bool weighted = false;
                    ar.str(id);
                    ar.pod(weighted);
                    ar.vec(keys, [&](Key& k) { ar.pod(k); });
                    if (!id.empty() && !keys.empty()) { cs[id].keys = keys; cs[id].weighted = weighted; cs[id].update(); }
                }
                app.curves.swap(cs);
            } else
                for (auto& kv : app.curves) { std::string id = kv.first; ar.str(id); ar.pod(kv.second.weighted); ar.vec(kv.second.keys, [&](Key& k) { ar.pod(k); }); }
        }
        if (ar.load) { g_keyDirty = true; g_keyApplied.clear(); g_keyAppliedM.clear(); updateKeyRange(app); }
    }
    {   // 0.19: rig controls
        uint32_t tag = ar.load ? 0u : 0x31474952u;   // "RIG1"
        ar.pod(tag);
        if (!ar.load || tag == 0x31474952u) {
            ar.pod(g_rig.on); ar.pod(g_rig.show);
            uint32_t n = (uint32_t)g_rig.controls.size(); ar.pod(n);
            if (ar.load) { if (n > 100000) n = 0; g_rig.controls.resize(n); }
            for (uint32_t i = 0; i < n; i++) ar.pod(g_rig.controls[i]);
            if (ar.load && g_rig.sel >= (int)g_rig.controls.size()) g_rig.sel = -1;
        } else if (ar.load) { g_rig.controls.clear(); rigExtrasClear(); g_rig.sel = -1; }
    }
    {   // 0.21: body collider edits, ragdoll settings
        uint32_t tag = ar.load ? 0u : 0x31474152u;   // "RAG1"
        ar.pod(tag);
        if (!ar.load || tag == 0x31474152u) {
            uint32_t n = (uint32_t)app.physics.bodyEdits.size(); ar.pod(n);
            if (ar.load) {
                std::map<std::pair<int, int>, Physics::BodyEdit> m;
                for (uint32_t i = 0; i < n && i < 100000; i++) { int ka = 0, kb = 0; Physics::BodyEdit e; ar.pod(ka); ar.pod(kb); ar.pod(e); m[{ ka, kb }] = e; }
                app.physics.bodyEdits = m; app.physics.applyBodyEdits();
            } else for (auto& kv : app.physics.bodyEdits) { int ka = kv.first.first, kb = kv.first.second; Physics::BodyEdit e = kv.second; ar.pod(ka); ar.pod(kb); ar.pod(e); }
            bool on = g_rd.on; int sf = g_rd.startFrame; bool sc2 = g_rd.selfCollision; float d = g_rd.damping, ls = g_rd.limitScale;
            ar.pod(on); ar.pod(sf); ar.pod(sc2); ar.pod(d); ar.pod(ls);
            uint32_t nj = (uint32_t)g_rd.joints.size(); ar.pod(nj);
            std::vector<RagdollJoint> js = g_rd.joints;
            if (ar.load) js.resize(std::min<uint32_t>(nj, 10000));
            for (uint32_t i = 0; i < nj && i < js.size(); i++) ar.pod(js[i]);
            if (ar.load) {
                bool changed = on != g_rd.on || sf != g_rd.startFrame || sc2 != g_rd.selfCollision || d != g_rd.damping || ls != g_rd.limitScale || js.size() != g_rd.joints.size();
                for (size_t i = 0; !changed && i < js.size(); i++) changed = std::memcmp(&js[i], &g_rd.joints[i], sizeof(RagdollJoint)) != 0;
                if (changed) { g_rd.on = on; g_rd.startFrame = sf; g_rd.selfCollision = sc2; g_rd.damping = d; g_rd.limitScale = ls; g_rd.joints = js; g_rd.cache.clear(); }
            }
        }
    }
    {   // 0.20: glass (transmission, IOR, dispersion, tint) per material
        uint32_t tag = ar.load ? 0u : 0x31534C47u;   // "GLS1"
        ar.pod(tag);
        if (!ar.load || tag == 0x31534C47u) {
            uint32_t n = (uint32_t)app.scene.materials.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) {
                Material tmp; Material& m = i < app.scene.materials.size() ? app.scene.materials[i] : tmp;
                ar.pod(m.transmission); ar.pod(m.ior); ar.pod(m.dispersion); ar.pod(m.glassTint);
            }
        }
    }
    {   // 0.24: meshes that cloth / hair collide with by their surface
        uint32_t tag = ar.load ? 0u : 0x314C434Du;   // "MCL1"
        ar.pod(tag);
        if (!ar.load || tag == 0x314C434Du) {
            uint32_t n = (uint32_t)app.physics.meshColliders.size(); ar.pod(n);
            if (ar.load) app.physics.meshColliders.assign(std::max<size_t>(n, app.scene.meshes.size()), 0);
            for (uint32_t i = 0; i < n; i++) ar.pod(app.physics.meshColliders[i]);
        } else if (ar.load) { ar.pos -= sizeof(tag); }
    }
    {   // 0.17: per material normal-map flips, per mesh "show back faces"
        uint32_t tag = ar.load ? 0u : 0x3247414Du;   // "MAG2"
        ar.pod(tag);
        if (!ar.load || tag == 0x3247414Du) {
            uint32_t n = (uint32_t)app.scene.materials.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) { uint8_t f = i < app.scene.materials.size() ? app.scene.materials[i].normalFlip : 0; ar.pod(f); if (ar.load && i < app.scene.materials.size()) app.scene.materials[i].normalFlip = f; }
            n = (uint32_t)app.scene.meshes.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) { bool t = i < app.scene.meshes.size() && app.scene.meshes[i].twoSided; ar.pod(t); if (ar.load && i < app.scene.meshes.size()) app.scene.meshes[i].twoSided = t; }
        }
    }
    {   // 0.24: camera shake feel
        uint32_t tag = ar.load ? 0u : 0x314B4853u;   // "SHK1"
        ar.pod(tag);
        if (!ar.load || tag == 0x314B4853u) {
            ar.pod(app.shakeAmount); ar.pod(app.shakeSpeed); ar.pod(app.shakeRough); ar.pod(app.shakeRoll); ar.pod(app.shakeMove); ar.pod(app.shakeHitFrames);
        } else if (ar.load) ar.pos -= sizeof(tag);
    }
    {   // 0.26: object types (Scene setup)
        uint32_t tag = ar.load ? 0u : 0x314C4F52u;   // "ROL1"
        ar.pod(tag);
        if (!ar.load || tag == 0x314C4F52u) {
            uint32_t n = (uint32_t)app.scene.meshes.size(); ar.pod(n);
            for (uint32_t i = 0; i < n; i++) {
                int r = i < app.scene.meshes.size() ? app.scene.meshes[i].role : 0;
                ar.pod(r);
                if (ar.load && i < app.scene.meshes.size() && app.scene.meshes[i].role != r) { app.scene.meshes[i].role = r; roleFlags(app.scene.meshes[i]); }
            }
        } else if (ar.load) ar.pos -= sizeof(tag);
    }
    {   // 0.26: camera cuts
        uint32_t tag = ar.load ? 0u : 0x31545543u;   // "CUT1"
        ar.pod(tag);
        if (!ar.load || tag == 0x31545543u) {
            ar.pod(app.useCuts);
            ar.vec(app.cuts, [&](App::Cut& c) { ar.pod(c.frame); ar.pod(c.cam); });
        } else if (ar.load) ar.pos -= sizeof(tag);
    }
    rbVisit(app, ar);   // 0.27: Rig Builder (guides, modules, IK/FK, spaces, twists, ribbons)
}

static void saveState(App& app, App::UndoEntry& e) {
    e.blob.clear(); e.refs.clear();
    Archive ar; ar.buf = &e.blob; ar.refs = &e.refs;
    visitState(app, ar);
}

static void restoreState(App& app, App::UndoEntry& e) {
    Archive ar; ar.load = true; ar.buf = &e.blob; ar.refs = &e.refs;
    PhysicsSettings before = app.physics.settings;
    visitState(app, ar);
    auto validSel = [&]() {
        switch (app.selKind) {
        case App::SelMesh: return app.selIndex >= 0 && app.selIndex < (int)app.scene.meshes.size();
        case App::SelSnapshot: return app.selIndex >= 0 && app.selIndex < (int)app.snapshots.size();
        case App::SelCollider: return app.selIndex >= 0 && app.selIndex < (int)app.colliders.size();
        case App::SelLight: return app.selIndex >= 0 && app.selIndex < app.settings.lightCount;
        case App::SelCamera: return app.selIndex >= 0 && app.selIndex < (int)app.userCameras.size();
        case App::SelGroup: return app.selIndex >= 0 && app.selIndex < (int)app.groups.size();
        case App::SelExtra: return app.selIndex >= 0 && app.selIndex < (int)app.scene.extras.size() && !app.scene.extras[app.selIndex].removed;
        default: return true;
        }
    };
    if (!validSel()) { app.selKind = App::SelNone; app.selIndex = -1; }
    if (std::memcmp(&before, &app.physics.settings, sizeof(before)) != 0) app.physics.markDirty();
    app.timeJumped = true;
}

// Call once per frame after the UI.
static void undoTrack(App& app) {
    if (ImGui::IsAnyItemActive() || ImGui::IsMouseDown(0) || ImGui::IsMouseDown(1) || ImGui::IsMouseDown(2)) return;
    App::UndoEntry e;
    saveState(app, e);
    if (!app.undoValid) { app.undoCurrent = std::move(e); app.undoValid = true; return; }
    if (e.blob == app.undoCurrent.blob) return;
    app.undoStack.push_back(std::move(app.undoCurrent));
    app.undoCurrent = std::move(e);
    app.redoStack.clear();
    const size_t kMaxSteps = 200;
    if (app.undoStack.size() > kMaxSteps) app.undoStack.erase(app.undoStack.begin());
}

static void showToast(App& app, const std::string& text) { app.toast = text; app.toastUntil = ImGui::GetTime() + 1.5; }

static void swapGeo(Mesh& m, App::MeshGeo& g) {
    std::swap(m.vertices, g.vertices); std::swap(m.indices, g.indices); std::swap(m.parts, g.parts);
    std::swap(m.faceSizes, g.faceSizes); std::swap(m.faceVerts, g.faceVerts); std::swap(m.faceFirstTri, g.faceFirstTri);
    std::swap(m.wireIndices, g.wireIndices); std::swap(m.baseWireIndices, g.baseWireIndices); std::swap(m.controlPoint, g.controlPoint);
    std::swap(m.colorSetNames, g.colorSetNames); std::swap(m.colors, g.colors);
    std::swap(m.localMin, g.localMin); std::swap(m.localMax, g.localMax); std::swap(m.pivot, g.pivot);
    std::swap(m.subdivApplied, g.subdivApplied);
    std::swap(m.baseVertices, g.baseVertices); std::swap(m.baseIndices, g.baseIndices); std::swap(m.baseParts, g.baseParts);
    std::swap(m.baseColors, g.baseColors); std::swap(m.baseControlPoint, g.baseControlPoint);
}
static void geometryRestored(App& app, int mi);   // GPU buffers, modeling state
// Before changing a mesh's geometry (an edit, a paint stroke): one undo step that brings it back.
static void pushGeoUndo(App& app, int mi, const char* label) {
    if (mi < 0 || mi >= (int)app.scene.meshes.size()) return;
    app.geoDirty = true;
    App::UndoEntry e;
    e.geoMesh = mi;
    e.geo = std::make_shared<App::MeshGeo>();
    const Mesh& m = app.scene.meshes[mi];
    App::MeshGeo& g = *e.geo;
    g.vertices = m.vertices; g.indices = m.indices; g.parts = m.parts; g.faceSizes = m.faceSizes; g.faceVerts = m.faceVerts; g.faceFirstTri = m.faceFirstTri;
    g.wireIndices = m.wireIndices; g.baseWireIndices = m.baseWireIndices; g.controlPoint = m.controlPoint; g.colorSetNames = m.colorSetNames; g.colors = m.colors;
    g.localMin = m.localMin; g.localMax = m.localMax; g.pivot = m.pivot; g.subdivApplied = m.subdivApplied;
    g.baseVertices = m.baseVertices; g.baseIndices = m.baseIndices; g.baseParts = m.baseParts; g.baseColors = m.baseColors; g.baseControlPoint = m.baseControlPoint;
    e.label = label;
    app.undoStack.push_back(std::move(e));
    app.redoStack.clear();
    // geometry steps are big: keep the last 40 of them
    int geoCount = 0;
    for (int i = (int)app.undoStack.size() - 1; i >= 0; i--)
        if (app.undoStack[i].geoMesh >= 0 && ++geoCount > 40) { app.undoStack[i].geo.reset(); app.undoStack[i].geoMesh = -2; }
}
static bool stepGeo(App& app, App::UndoEntry& e) {   // swaps a geometry step in; false for a normal step
    if (e.geoMesh == -2) return true;   // (dropped: too old)
    if (e.geoMesh == -3) {   // texture paint: swap the pixels
        if (e.texPixels && e.texIndex >= 0 && e.texIndex < (int)app.scene.textures.size() && e.texPixels->size() == app.scene.textures[e.texIndex].rgba.size()) {
            std::swap(app.scene.textures[e.texIndex].rgba, *e.texPixels);
            app.renderer.refreshTexture(app.scene, e.texIndex);
            app.renderer.invalidateRayTracing();
            const TextureData& T = app.scene.textures[e.texIndex];
            if (!T.path.empty()) stbi_write_png(T.path.c_str(), T.width, T.height, 4, T.rgba.data(), T.width * 4);
        }
        return true;
    }
    if (e.geoMesh < 0 || !e.geo) return false;
    if (e.geoMesh < (int)app.scene.meshes.size()) { swapGeo(app.scene.meshes[e.geoMesh], *e.geo); geometryRestored(app, e.geoMesh); }
    return true;
}
static void undo(App& app) {
    if (app.undoStack.empty()) { showToast(app, "Nothing to undo"); return; }
    App::UndoEntry& top = app.undoStack.back();
    if (top.geoMesh != -1) {
        stepGeo(app, top);
        std::string l = top.label;
        app.redoStack.push_back(std::move(top));
        app.undoStack.pop_back();
        showToast(app, "Undo " + l + "  (" + std::to_string(app.undoStack.size()) + " left)");
        return;
    }
    app.redoStack.push_back(std::move(app.undoCurrent));
    app.undoCurrent = std::move(app.undoStack.back());
    app.undoStack.pop_back();
    restoreState(app, app.undoCurrent);
    showToast(app, "Undo  (" + std::to_string(app.undoStack.size()) + " left)");
}
static void redo(App& app) {
    if (app.redoStack.empty()) { showToast(app, "Nothing to redo"); return; }
    App::UndoEntry& top = app.redoStack.back();
    if (top.geoMesh != -1) {
        stepGeo(app, top);
        std::string l = top.label;
        app.undoStack.push_back(std::move(top));
        app.redoStack.pop_back();
        showToast(app, "Redo " + l);
        return;
    }
    app.undoStack.push_back(std::move(app.undoCurrent));
    app.undoCurrent = std::move(app.redoStack.back());
    app.redoStack.pop_back();
    restoreState(app, app.undoCurrent);
    showToast(app, "Redo");
}

// ============================================================================
// Export (playblast / high quality frames -> PNG -> MP4)
// ============================================================================
// Before rendering over files that are already there: ask (Overwrite / Keep both / Cancel).
struct PendingExport { bool ask = false; bool single = false; std::string base, folder, existing; };
static PendingExport g_pendingExport;
static std::string exportBaseName(const App& app, bool singleFrame) {
    std::string b = app.exportName[0] ? app.exportName : "shot";
    return singleFrame ? b + "_still" : b;
}
static bool outputExists(const std::string& p) { std::error_code ec; return std::filesystem::exists(std::filesystem::u8path(p), ec); }
// The first file this render would replace ("" if none)
static std::string exportClash(const App& app, bool singleFrame, const std::string& folder, const std::string& base) {
    const bool video = !singleFrame && app.outputFormat != 1;
    if (video) { std::string v = folder + "\\" + base + ".mp4"; if (outputExists(v)) return v; }
    if (singleFrame) { std::string f = folder + "\\" + base + ".png"; return outputExists(f) ? f : std::string(); }
    if (app.outputFormat != 0) {
        std::string f = folder + "\\" + base + "_0000.png";
        if (outputExists(f)) return f;
    }
    return "";
}
static void beginExport(App& app, bool singleFrame, const std::string& folder, const std::string& base);
static double videoMbps(int w, int h, double fps, int quality) { return VideoWriter::bitrateFor(w & ~1, h & ~1, fps, quality) / 1e6; }
static void startExport(App& app, bool singleFrame) {
    std::string folder = app.exportFolder[0] ? app.exportFolder : (exeDirectory() + "renders");
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(folder), ec);
    if (ec) { app.message = "Could not create output folder:\n" + folder; return; }
    if (app.job.active) return;
    std::string base = exportBaseName(app, singleFrame);
    if (app.exportAsk) {   // Save As, starting in the Folder with the Name filled in
        const bool mp4 = !singleFrame && app.outputFormat != 1;
        std::string p = mp4 ? saveFileDialog(app.hwnd, L"MP4 video (*.mp4)\0*.mp4\0", L"mp4", folder + "\\" + base + ".mp4")
                            : saveFileDialog(app.hwnd, L"PNG image (*.png)\0*.png\0", L"png", folder + "\\" + base + ".png");
        if (p.empty()) return;   // cancelled
        std::filesystem::path fp = std::filesystem::u8path(p);
        std::string f = fp.parent_path().u8string(), b = fp.stem().u8string();
        if (!singleFrame && !mp4) { std::string cl = exportClash(app, singleFrame, f, b); if (!cl.empty()) { g_pendingExport.ask = true; g_pendingExport.single = singleFrame; g_pendingExport.base = b; g_pendingExport.folder = f; g_pendingExport.existing = cl; return; } }
        beginExport(app, singleFrame, f, b);   // (the dialog already asked about replacing the file)
        return;
    }
    std::string clash = exportClash(app, singleFrame, folder, base);
    if (!clash.empty()) {
        g_pendingExport.ask = true; g_pendingExport.single = singleFrame;
        g_pendingExport.base = base; g_pendingExport.folder = folder; g_pendingExport.existing = clash;
        return;
    }
    beginExport(app, singleFrame, folder, base);
}
static void overwritePrompt(App& app) {
    if (g_pendingExport.ask && !ImGui::IsPopupOpen("Overwrite?")) ImGui::OpenPopup("Overwrite?");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Overwrite?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        PendingExport& p = g_pendingExport;
        ImGui::TextUnformatted("This render would replace a file that's already there:");
        ImGui::TextDisabled("%s", p.existing.c_str());
        ImGui::Spacing();
        const float w = ImGui::GetFontSize() * 7;
        if (ImGui::Button("Overwrite", ImVec2(w, 0))) { p.ask = false; ImGui::CloseCurrentPopup(); beginExport(app, p.single, p.folder, p.base); }
        ImGui::SameLine();
        if (ImGui::Button("Keep both", ImVec2(w, 0))) {   // a new name: shot_2, shot_3...
            std::string b;
            for (int k = 2; k < 10000; k++) { b = p.base + "_" + std::to_string(k); if (exportClash(app, p.single, p.folder, b).empty()) break; }
            p.ask = false; ImGui::CloseCurrentPopup(); beginExport(app, p.single, p.folder, b);
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Save the new render with a number added to its name");
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(w, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { p.ask = false; ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
}
static void beginExport(App& app, bool singleFrame, const std::string& folder, const std::string& base) {
    ExportJob& j = app.job;
    j.active = true;
    j.index = 0;
    j.folder = folder;
    j.baseName = base;
    j.single = singleFrame;
    if (singleFrame) {
        j.startFrame = frameOf(app, app.time);
        j.count = 1;
    } else {
        j.startFrame = std::min(app.exportStart, app.exportEnd);
        j.count = std::abs(app.exportEnd - app.exportStart) + 1;
        // A loop's last frame repeats its first pose: drop it so the video loops without a hitch
        if (app.exportSeamless && j.count > 2) j.count--;
    }
    j.started = std::chrono::steady_clock::now();
    j.writePng = singleFrame || app.outputFormat != 0;
    j.loops = (!singleFrame && app.outputFormat != 1) ? std::clamp(app.exportLoops, 1, 100) : 1;
    j.cache.clear();
    // keep the first pass in memory for the repeats when it fits (otherwise the repeats are rendered again - same result)
    j.useCache = j.loops > 1 && (double)j.count * app.exportW * app.exportH * 4 < 1.5e9;
    j.video.reset();
    j.videoPath.clear();
    if (!singleFrame && j.count > 1 && app.outputFormat != 1) {
        j.videoPath = folder + "\\" + j.baseName + ".mp4";
        j.video = std::make_unique<VideoWriter>();
        std::string err;
        if (!j.video->open(j.videoPath, app.exportW, app.exportH, app.scene.fps, err, std::clamp(app.videoQuality, 0, 2))) {
            j.video.reset();
            j.writePng = true;
            app.message = "MP4 isn't available: " + err + "\nRendering PNG frames instead.";
        }
    }
    app.playing = false;
}

static std::string framePath(const ExportJob& j, int index) {
    if (j.single) return j.folder + "\\" + j.baseName + ".png";
    char name[64];
    snprintf(name, sizeof(name), "_%04d.png", index);
    return j.folder + "\\" + j.baseName + name;
}

// Settings used for final frames (quality boost, no helper grid).
static RenderSettings exportSettings(const App& app, int& ss) {
    RenderSettings rs = app.settings;
    ss = 1;                                         // supersampling factor
    if (app.exportHQ) {
        rs.msaa = 8; rs.shadowSize = 4096;
        ss = 2;
    }
    if (rs.rayTraced && rs.mode == 0) { ss = 1; rs.rtScale = 1.0f; }   // ray traced: anti-aliased by its samples
    rs.grid = false;                                // never render the grid into final frames
    if (!rs.wireInRenders) rs.wireframe = 0;
    rs.showJoints = rs.showJoints && app.jointsInRenders;
    return rs;
}

// Renders one image offscreen and returns it at w x h (box-filtered down when supersampled).
static bool renderImage(App& app, const std::vector<DrawInstance>& inst, const RenderSettings& rs, int ss,
                        const CameraView& cam, const Vec3& bmin, const Vec3& bmax, int w, int h, std::vector<uint8_t>& out) {
    // Keep GPU memory sane on small cards: (w*2)*(h*2)*8 samples gets big fast.
    if (ss > 1 && (double)w * ss * h * ss * rs.msaa * 8 > 512.0 * 1024 * 1024) ss = 1;
    app.renderer.ensureTarget(app.exportRT, w * ss, h * ss, rs.msaa);
    RenderExtras ex;
    if (rs.rayTraced && rs.mode == 0) { ex.rtReset = true; ex.rtSamples = std::max(1, rs.rtRenderSamples); }
    RenderSettings lrs = lightsForModel(app, rs, app.poseAngle);
    addGlowLights(app, lrs);
    app.renderer.render(app.exportRT, app.scene, inst, lrs, cam, bmin, bmax, ex);
    std::vector<uint8_t> pixels;
    if (!app.renderer.readPixels(app.exportRT, pixels)) return false;
    if (ss == 1) { out.swap(pixels); return true; }
    out.resize((size_t)w * h * 4);
    int W = app.exportRT.width;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            for (int c = 0; c < 4; c++) {
                const uint8_t* p = &pixels[((size_t)(y * 2) * W + x * 2) * 4 + c];
                int sum = p[0] + p[4] + p[(size_t)W * 4] + p[(size_t)W * 4 + 4];
                out[((size_t)y * w + x) * 4 + c] = (uint8_t)((sum + 2) / 4);
            }
    return true;
}

// Renders a few export frames per app frame so the UI stays responsive.
// Physics restarts at the first frame and steps exactly one frame each time, so every
// export of the same shot is identical.
static void finishVideo(App& app) {
    ExportJob& j = app.job;
    if (!j.video) return;
    if (j.video->close()) j.lastOutput = j.videoPath;   // finished or cancelled: finish the MP4 so it plays
    else app.message = "The video encoder could not finish the MP4.";
    j.video.reset();
}

static void stepExport(App& app) {
    ExportJob& j = app.job;
    if (!j.active) { finishVideo(app); return; }
    auto budgetEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(40);
    int ss = 1;
    RenderSettings rs = exportSettings(app, ss);
    std::vector<uint8_t> image;

    while (j.active && std::chrono::steady_clock::now() < budgetEnd) {
        const int fi = j.index % std::max(1, j.count);   // frame within the range (repeats loop it)
        const bool repeat = j.index >= j.count;
        if (repeat && j.useCache && fi < (int)j.cache.size()) {
            if (j.video && !j.video->writeFrame(j.cache[fi].data(), app.exportW)) { app.message = "Writing the video failed (disk full?)."; j.video->close(); j.video.reset(); j.active = false; break; }
            j.index++;
            if (j.index >= j.total()) j.active = false;
            continue;
        }
        if (j.count > 1) {   // a sequence: pose + simulate this frame (a still uses the live pose as it is)
            double t = (j.startFrame + fi) / app.scene.fps;
            float angle = (app.exportTurntable && j.count > 1) ? 360.0f * fi / j.count : app.turntableAngle;
            computePose(app, t, angle);
            simulate(app, 1.0 / app.scene.fps, fi == 0);
            updateBounds(app);
        }
        CameraView cam = buildCamera(app, (float)app.exportW / app.exportH);
        if (!renderImage(app, buildInstances(app), rs, ss, cam, app.stageMin, app.stageMax, app.exportW, app.exportH, image)) {
            app.message = "Reading the frame back failed."; j.active = false; break;
        }
        if (j.useCache && !repeat) j.cache.push_back(image);
        if (j.video && !j.video->writeFrame(image.data(), app.exportW)) {
            app.message = "Writing the video failed (disk full?).";
            j.video->close(); j.video.reset();
            j.active = false;
            break;
        }
        if (j.writePng && !repeat) {
            std::string file = framePath(j, j.index);
            if (!stbi_write_png(file.c_str(), app.exportW, app.exportH, 4, image.data(), app.exportW * 4)) {
                app.message = "Could not write " + file;
                j.active = false;
                break;
            }
            j.lastOutput = file;
        }
        j.index++;
        if (j.index >= j.total()) j.active = false;
    }
    if (!j.active) {
        const bool finished = j.index >= j.total();
        j.cache.clear(); j.cache.shrink_to_fit();
        const bool hadVideo = (bool)j.video;
        finishVideo(app);
        app.exportRT.release();          // give the memory back when done
        if (j.count > 1) app.timeJumped = true;
        if (finished && app.message.empty()) {   // tell you it's done (and flash the taskbar if you're elsewhere)
            double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - j.started).count();
            char b[96];
            if (j.loops > 1) snprintf(b, sizeof(b), "%d frames x %d loops in %.0f s", j.count, j.loops, secs);
            else snprintf(b, sizeof(b), "%d frame%s in %.0f s", j.count, j.count == 1 ? "" : "s", secs);
            app.message = std::string("Render finished - ") + b + ".\n\nSaved: " +
                          (hadVideo && !j.lastOutput.empty() ? j.lastOutput : (j.folder + "\\" + j.baseName + "_####.png")) +
                          "\n\nThe Render panel has Play video / Open folder buttons.";
            FLASHWINFO fw = { sizeof(fw), app.hwnd, FLASHW_TRAY | FLASHW_TIMERNOFG, 3, 0 };
            FlashWindowEx(&fw);
        }
    }
}

// Turnaround sheet: the current pose from several angles side by side in one image,
// same scale in every view (orthographic by default, like a model sheet).
static void renderTurnaround(App& app) {
    std::string folder = app.exportFolder[0] ? app.exportFolder : (exeDirectory() + "renders");
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(folder), ec);
    if (ec) { app.message = "Could not create output folder:\n" + folder; return; }

    std::vector<float> angles;
    switch (app.turnViews) {
    case 3: angles = { 0, 90, 180 }; break;
    case 5: angles = { 0, 45, 90, 135, 180 }; break;
    case 8: angles = { 0, 45, 90, 135, 180, 225, 270, 315 }; break;
    default: angles = { 0, 45, 90, 180 }; break;
    }
    int ss = 1;
    RenderSettings rs = exportSettings(app, ss);
    rs.vignette = 0.0f;
    rs.lightsFollowCamera = false;

    // Frame: same height for every view, wide enough for the model at any angle.
    Vec3 bmin, bmax;
    app.scene.computeBounds(app.nodeWorld, bmin, bmax);
    Vec3 pivot = (bmin + bmax) * 0.5f;
    float rxz = 0;
    for (int c = 0; c < 4; c++) {
        Vec3 p((c & 1) ? bmax.x : bmin.x, 0, (c & 2) ? bmax.z : bmin.z);
        rxz = std::max(rxz, length(Vec3(p.x - pivot.x, 0, p.z - pivot.z)));
    }
    float y0 = std::min(bmin.y, app.scene.groundHeight), y1 = bmax.y;
    float height = std::max((y1 - y0) * 1.12f, 2.2f * rxz / app.turnTileAspect);
    Vec3 target(pivot.x, (y0 + y1) * 0.5f, pivot.z);
    Vec3 fitMin(pivot.x - rxz, y0, pivot.z - rxz), fitMax(pivot.x + rxz, y1, pivot.z + rxz);
    float size = std::max(height, 2 * rxz);

    const int tileH = app.exportH;
    const int tileW = std::max(16, (int)std::lround(tileH * app.turnTileAspect));
    const int sheetW = tileW * (int)angles.size();
    std::vector<uint8_t> sheet((size_t)sheetW * tileH * 4), tile;

    CameraView cam;
    cam.ortho = app.turnOrtho;
    if (cam.ortho) {
        float dist = size * 4.0f;
        cam.position = target + Vec3(0, 0, dist);
        cam.view = lookAtRH(cam.position, target, Vec3(0, 1, 0));
        cam.orthoHeight = height;
        cam.proj = orthoRH(height * app.turnTileAspect, height, size * 0.05f, dist + size * 3.0f);
        cam.fovY = 0.4f;
    } else {
        cam.fovY = 20.0f * kPi / 180.0f;   // long lens = little distortion
        float dist = (height * 0.5f) / std::tan(cam.fovY * 0.5f);
        cam.position = target + Vec3(0, 0, dist);
        cam.view = lookAtRH(cam.position, target, Vec3(0, 1, 0));
        cam.proj = perspectiveRH(cam.fovY, app.turnTileAspect, dist * 0.05f, dist + size * 3.0f);
    }

    std::vector<DrawInstance> inst = buildInstances(app, false);
    for (size_t v = 0; v < angles.size(); v++) {
        Vec3 piv(pivot.x, 0, pivot.z);
        inst[0].root = translation(piv) * rotationY(-angles[v]) * translation(-piv);
        if (!renderImage(app, inst, rs, ss, cam, fitMin, fitMax, tileW, tileH, tile)) { app.message = "Rendering the turnaround failed."; return; }
        for (int y = 0; y < tileH; y++)
            std::memcpy(&sheet[((size_t)y * sheetW + v * tileW) * 4], &tile[(size_t)y * tileW * 4], (size_t)tileW * 4);
    }
    app.exportRT.release();
    std::string base = app.exportName[0] ? app.exportName : "shot";
    std::string file = folder + "\\" + base + "_turnaround.png";
    if (!stbi_write_png(file.c_str(), sheetW, tileH, 4, sheet.data(), sheetW * 4)) { app.message = "Could not write " + file; return; }
    app.job.folder = folder;
    app.job.lastOutput = file;
}

// ============================================================================
// UI
// ============================================================================
// Small icons from the Segoe icon font that ships with Windows 10 (Segoe MDL2 Assets)
// and Windows 11 (Segoe Fluent Icons). If neither is found, labels show without icons.
#define IC_FOLDER "\xEE\xA2\xB7"
#define IC_EDIT "\xEE\x9C\x8F"
#define IC_ADD "\xEE\x9C\x90"
#define IC_VIEW "\xEE\xA2\x90"
#define IC_HELP "\xEE\xA2\x97"
#define IC_LIST "\xEE\xA3\xBD"
#define IC_LIGHT "\xEE\x9C\x86"
#define IC_COLOR "\xEE\x9E\x90"
#define IC_BOLT "\xEE\xA5\x85"
#define IC_CAMERA "\xEE\x9C\xA2"
#define IC_PLAY "\xEE\x9D\xA8"
#define IC_PAUSE "\xEE\x9D\xA9"
#define IC_EYE "\xEE\x9E\xB3"
#define IC_PICTURE "\xEE\xA2\xB9"
#define IC_UNDO "\xEE\x9E\xA7"
#define IC_REDO "\xEE\x9E\xA6"
#define IC_DELETE "\xEE\x9D\x8D"
#define IC_SETTINGS "\xEE\x9C\x93"
#define IC_VIDEO "\xEE\x9C\x94"
#define IC_PEOPLE "\xEE\x9C\x96"
#define IC_LAYERS "\xEE\xA0\x9E"
#define IC_CHEVRON "\xEE\x9C\x8D"

// "icon  text", or just "text" without the icon font. Ring buffer: ImGui copies labels right away.
static const char* IL(const char* icon, const char* text) {
    static std::string ring[24];
    static int k = 0;
    std::string& s = ring[k++ % 24];
    s = g_icons ? std::string(icon) + "  " + text : std::string(text);
    return s.c_str();
}
static bool nearestVertex(App& app, const CameraView& cam, ImVec2 origin, ImVec2 mouse, int excludeInst, int excludeMesh, Vec3& out);
static void setRayTraced(App& app, bool on);
static void deleteLight(App& app, int i);
static void deleteSelectedOne(App& app);
static void forEachPosedMesh(App& app, const std::function<void(int inst, int mesh, const std::vector<Vec3>& pos)>& fn);
static void selectItem(App& app, App::SelKind k, int i);
static int g_ctxStudio = 0;
static int g_deleteMaterial = -1;
static int g_lastPreset = 0;   // the lighting setup last applied
static void makeMeshCloth(App& app, int mi);
static bool sceneIcons(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool allowClick);
static bool paintViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered);
static void paintPanel(App& app, ImVec2 origin);
static bool modelViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered);
static void modelingMenuItems(App& app);
static bool modelingKeys(App& app);
static bool modelingActive();      // a component mode or a modeling tool owns the viewport
static float modelHardAngle(int mi);
static void modelingWindow(App& app);
static void uvEditorWindow(App& app);
static bool bindSkin(App& app, int mi);
static bool rigViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered);
static bool guideViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered);
static bool rbGuideSelected();
static bool socketOverlay(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered);
static bool g_overlayGizmoBusy = false;   // a rig control's / guide's gizmo under the mouse (the viewport's click-catcher steps aside next frame)
static bool rigKeys(App& app);
static bool physicsOverlay(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered);
static void cameraOverlay(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam);
static void pinClothTop(App& app, int mi, float fraction);
static void componentOverlay(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam);
static void startPaint(App& app, int mi, int target = 0);
static void endPaint(App& app);

static const char* chevron() { return g_icons ? " " IC_CHEVRON : " v"; }

static const ImVec4 kLabelText(0.72f, 0.72f, 0.72f, 1.0f);    // labels: a step dimmer than values
static const ImVec4 kSectionHeader(0.255f, 0.255f, 0.255f, 1.0f);
static const ImVec4 kSectionHeaderHover(0.30f, 0.30f, 0.30f, 1.0f);
static const ImVec4 kSectionBody(0.155f, 0.155f, 0.155f, 1.0f); // content sits on a darker grey

// Neutral off-grey theme in the spirit of Blender.
static void applyTheme(float dpi) {
    ImGui::StyleColorsDark();
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding = 4; st.ChildRounding = 4; st.FrameRounding = 4; st.PopupRounding = 4;
    st.ScrollbarRounding = 6; st.GrabRounding = 4; st.TabRounding = 4;
    st.WindowBorderSize = 1; st.ChildBorderSize = 0; st.FrameBorderSize = 0; st.PopupBorderSize = 1; st.TabBorderSize = 0;
    st.WindowPadding = ImVec2(8, 8); st.FramePadding = ImVec2(7, 2);
    st.ItemSpacing = ImVec2(7, 5); st.ItemInnerSpacing = ImVec2(5, 4);
    st.IndentSpacing = 8; st.ScrollbarSize = 12; st.GrabMinSize = 10;
    st.WindowMinSize = ImVec2(280, 90);   // also the minimum width/height of docked panels
    st.DockingSeparatorSize = 2;
    st.SeparatorTextBorderSize = 1;
    st.SeparatorTextPadding = ImVec2(0, 4);
    st.WindowMenuButtonPosition = ImGuiDir_None;
    st.WindowTitleAlign = ImVec2(0, 0.5f);

    auto g = [](int hex, float a = 1.0f) {
        return ImVec4(((hex >> 16) & 255) / 255.0f, ((hex >> 8) & 255) / 255.0f, (hex & 255) / 255.0f, a);
    };
    const ImVec4 blue = g(0x4772b3), blueHi = g(0x5680c2);
    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = g(0xececec);              c[ImGuiCol_TextDisabled] = g(0x8a8a8a);
    c[ImGuiCol_WindowBg] = g(0x303030);          c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = g(0x1f1f1f, 0.98f);
    c[ImGuiCol_Border] = g(0x1a1a1a);            c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg] = g(0x484848);           c[ImGuiCol_FrameBgHovered] = g(0x575757);
    c[ImGuiCol_FrameBgActive] = g(0x606060);
    c[ImGuiCol_TitleBg] = g(0x1d1d1d);           c[ImGuiCol_TitleBgActive] = g(0x1d1d1d); c[ImGuiCol_TitleBgCollapsed] = g(0x1d1d1d);
    c[ImGuiCol_MenuBarBg] = g(0x232323);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = g(0x5a5a5a);     c[ImGuiCol_ScrollbarGrabHovered] = g(0x6a6a6a); c[ImGuiCol_ScrollbarGrabActive] = g(0x7a7a7a);
    c[ImGuiCol_CheckMark] = g(0xffffff);
    c[ImGuiCol_SliderGrab] = blue;               c[ImGuiCol_SliderGrabActive] = blueHi;
    c[ImGuiCol_Button] = g(0x4f4f4f);            c[ImGuiCol_ButtonHovered] = g(0x606060);
    c[ImGuiCol_ButtonActive] = blue;
    c[ImGuiCol_Header] = g(0x3d3d3d);            c[ImGuiCol_HeaderHovered] = g(0x474747); c[ImGuiCol_HeaderActive] = blue;
    c[ImGuiCol_Separator] = g(0x3a3a3a);         c[ImGuiCol_SeparatorHovered] = blue;     c[ImGuiCol_SeparatorActive] = blueHi;
    c[ImGuiCol_ResizeGrip] = ImVec4(0, 0, 0, 0); c[ImGuiCol_ResizeGripHovered] = blue;    c[ImGuiCol_ResizeGripActive] = blueHi;
    c[ImGuiCol_Tab] = g(0x232323);               c[ImGuiCol_TabHovered] = g(0x3d3d3d);
    c[ImGuiCol_TabSelected] = g(0x303030);       c[ImGuiCol_TabSelectedOverline] = g(0xff9f1c);  // Blender-orange accent
    c[ImGuiCol_TabDimmed] = g(0x232323);         c[ImGuiCol_TabDimmedSelected] = g(0x303030);
    c[ImGuiCol_TabDimmedSelectedOverline] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_DockingPreview] = g(0x4772b3, 0.5f); c[ImGuiCol_DockingEmptyBg] = g(0x1d1d1d);
    c[ImGuiCol_TextSelectedBg] = g(0x4772b3, 0.5f); c[ImGuiCol_NavCursor] = blue;
    c[ImGuiCol_PlotHistogram] = blue;            c[ImGuiCol_PlotLines] = blue;

    st.ScaleAllSizes(dpi);
    st.FontScaleDpi = dpi;
}

// Workspaces (top right): panel layouts for different jobs, like Maya / Blender
static const char* kWorkspaces[] = { "Showcase", "Modeling", "Animation", "Texturing", "Rendering", "Lighting", "Physics", "Rigging" };
static const int kWorkspaceCount = 8;
// listed in pipeline order: Showcase, then model -> texture -> rig -> animate -> simulate -> light -> render
static const int kWorkspaceOrder[kWorkspaceCount] = { 0, 1, 3, 7, 2, 6, 5, 4 };
static void buildDefaultLayout(ImGuiID dock) {
    ImGui::DockBuilderRemoveNode(dock);
    ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dock, ImGui::GetMainViewport()->WorkSize);
    const int w = g_workspace;
    // Modeling / Texturing: the most viewport; Animation: a tall bottom for the timeline and graph
    const float rightSize = w == 1 ? 0.22f : w == 3 ? 0.30f : (w == 4 || w == 5 || w == 6) ? 0.30f : 0.27f;
    const float leftSize = (w == 1 || w == 3) ? 0.15f : 0.19f;
    const float bottomSize = (w == 0 || w == 2) ? 0.38f : w == 6 ? 0.24f : 0.16f;
    ImGuiID center = dock;
    ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, leftSize, nullptr, &center);
    ImGuiID right = w == 3 ? 0 : ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, rightSize, nullptr, &center);   // (Texturing: no side panels, the UV editor has its own toolkit)
    ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, bottomSize, nullptr, &center);
    ImGui::DockBuilderDockWindow("###outliner", left);
    // the first panel docked is the first tab
    switch (w) {
    case 1:  // Modeling: the toolkit, shading / smooth preview, materials to drag on
        ImGui::DockBuilderDockWindow("###modeling", right); ImGui::DockBuilderDockWindow("###visuals", right); ImGui::DockBuilderDockWindow("###materials", right); break;
    case 2:  // Animation: timeline, graph editor and sequencer below
        ImGui::DockBuilderDockWindow("###visuals", right); ImGui::DockBuilderDockWindow("###physics", right); break;
    case 3: {  // Texturing: the UV editor beside the viewport, painting and materials on the right
        ImGuiID uv = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.52f, nullptr, &center);
        ImGui::DockBuilderDockWindow("###uveditor", uv); break;
    }
    case 4: {  // Rendering: render settings above, lights and the look below (fewer tabs per bar: all names show)
        ImGuiID right2 = ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, 0.5f, nullptr, &right);
        ImGui::DockBuilderDockWindow("###render", right); ImGui::DockBuilderDockWindow("###lights", right2);
        ImGui::DockBuilderDockWindow("###visuals", right2); break;
    }
    case 5: {  // Lighting: lights and the look side by side
        ImGuiID right2 = ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, 0.45f, nullptr, &right);
        ImGui::DockBuilderDockWindow("###lights", right); ImGui::DockBuilderDockWindow("###visuals", right2); break;
    }
    case 6:  // Physics: physics wide, timeline for caching
        ImGui::DockBuilderDockWindow("###physics", right); break;
    case 7:  // Rigging: the toolkit (bind, paint weights), the look for checking deformation
        ImGui::DockBuilderDockWindow("###rigging", right); ImGui::DockBuilderDockWindow("###visuals", right); break;
    default: {   // two stacks on the right so every tab's name fits: the look and lights, then materials / render / physics
        ImGuiID right2 = ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, 0.48f, nullptr, &right);
        ImGui::DockBuilderDockWindow("###visuals", right); ImGui::DockBuilderDockWindow("###lights", right);
        ImGui::DockBuilderDockWindow("###materials", right2); ImGui::DockBuilderDockWindow("###render", right2);
        ImGui::DockBuilderDockWindow("###physics", right2); break;
    }
    }
    if (w == 0 || w == 2) {   // the time slider on top, the Sequencer / Graph Editor under it: scrub and edit keys together
        ImGuiID below = ImGui::DockBuilderSplitNode(bottom, ImGuiDir_Down, 0.64f, nullptr, &bottom);
        ImGui::DockBuilderDockWindow("###timeline", bottom);
        ImGui::DockBuilderDockWindow("###graph", below);
        ImGui::DockBuilderDockWindow("###sequencer", below);
    } else {
        ImGui::DockBuilderDockWindow("###timeline", bottom);
        ImGui::DockBuilderDockWindow("###sequencer", bottom);
        ImGui::DockBuilderDockWindow("###graph", bottom);
    }
    ImGui::DockBuilderDockWindow("###viewport", center);
    ImGui::DockBuilderFinish(dock);
}
// Each workspace shows only the panels for that job (Window menu brings any back)
static void setWorkspace(App& app, int w) {
    g_workspace = w;
    app.resetLayout = true;
    app.showScene = app.showTimeline = app.showVisuals = true;
    app.showLook = app.showMaterials = app.showExport = app.showPhysics = true;
    app.showSequencer = w == 0 || w == 2;
    app.showGraph = w == 0 || w == 2;
    app.showModeling = w == 1 || w == 3;
    app.showRigging = w == 7;
    app.showUV = w == 3;
    switch (w) {
    case 1: app.showLook = app.showExport = app.showPhysics = app.showTimeline = false; break;               // Modeling
    case 2: app.showMaterials = app.showLook = app.showExport = false; app.showSequencer = true; break;     // Animation
    case 3: app.showLook = app.showExport = app.showPhysics = app.showTimeline = app.showModeling = app.showMaterials = app.showVisuals = false; break;   // Texturing (the UV editor holds its tools)
    case 4: app.showPhysics = app.showMaterials = false; break;                                            // Rendering
    case 5: app.showExport = app.showPhysics = app.showMaterials = false; break;                           // Lighting
    case 6: app.showMaterials = app.showExport = app.showLook = app.showVisuals = false; break;            // Physics
    case 7: app.showMaterials = app.showExport = app.showLook = app.showPhysics = false; app.settings.showJoints = true; break;   // Rigging
    default: break;
    }
}

// ---------------------------------------------------------------------------
// Layout helpers: labels in a left column, values in a right column, help on hover.
// ---------------------------------------------------------------------------
static ImVec2 g_labelMin, g_labelMax;
static bool g_labelPending = false;

static float labelWidth() {
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    return std::clamp(ImGui::GetContentRegionAvail().x * 0.40f, 78.0f * dpi, 150.0f * dpi);
}

// Draws "label" in the left column and puts the cursor at the value column (full width).
static void leftLabel(const char* label) {
    const char* end = ImGui::FindRenderedTextEnd(label);
    const float w = labelWidth();
    const float x0 = ImGui::GetCursorPosX();
    ImGui::AlignTextToFramePadding();
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 q(p.x + w - 6.0f, p.y + ImGui::GetFrameHeight());
    ImGui::PushClipRect(p, q, true);
    ImGui::PushStyleColor(ImGuiCol_Text, kLabelText);
    ImGui::TextUnformatted(label, end);
    ImGui::PopStyleColor();
    ImGui::PopClipRect();
    g_labelMin = p; g_labelMax = q; g_labelPending = true;
    ImGui::SameLine(x0 + w);
    ImGui::SetNextItemWidth(-FLT_MIN);
}
static const char* hiddenId(const char* label) {
    static char buf[4][160];
    static int k = 0;
    char* b = buf[k++ & 3];
    snprintf(b, 160, "##%s", label);
    return b;
}

// Help text on hover (over the widget or its label) instead of "(?)" markers.
static void helpMarker(const char* text) {
    bool hover = ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled);
    if (!hover && g_labelPending) {
        float iy = ImGui::GetItemRectMin().y;
        if (iy >= g_labelMin.y - 2 && iy <= g_labelMax.y && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(g_labelMin, g_labelMax))
            hover = true;
    }
    g_labelPending = false;
    if (hover && ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

static bool lSliderFloat(const char* l, float* v, float a, float b, const char* fmt = "%.2f", ImGuiSliderFlags fl = 0) { leftLabel(l); return ImGui::SliderFloat(hiddenId(l), v, a, b, fmt, fl); }
static bool lSliderInt(const char* l, int* v, int a, int b, const char* fmt = "%d") { leftLabel(l); return ImGui::SliderInt(hiddenId(l), v, a, b, fmt); }
static bool lCombo(const char* l, int* v, const char* const items[], int n) { leftLabel(l); return ImGui::Combo(hiddenId(l), v, items, n); }
static bool lBeginCombo(const char* l, const char* preview) { leftLabel(l); return ImGui::BeginCombo(hiddenId(l), preview); }
static bool lDragFloat3(const char* l, float* v, float speed, float a, float b, const char* fmt) { leftLabel(l); return ImGui::DragFloat3(hiddenId(l), v, speed, a, b, fmt); }
static bool lInputText(const char* l, char* buf, size_t n) { leftLabel(l); return ImGui::InputText(hiddenId(l), buf, n); }
static bool lInputInt(const char* l, int* v) { leftLabel(l); return ImGui::InputInt(hiddenId(l), v); }
static bool lInputInt2(const char* l, int* v) { leftLabel(l); return ImGui::InputInt2(hiddenId(l), v); }
// Checkboxes sit in the value column with their text on the right (like Blender).
static bool lCheckbox(const char* l, bool* v) {
    g_labelPending = false;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
    return ImGui::Checkbox(l, v);
}

// ---------------------------------------------------------------------------
// Eyedropper: pick a colour from anywhere on the screen.
// ---------------------------------------------------------------------------
struct Eyedropper {
    bool active = false;
    float* target = nullptr;
    int* presetToCustom = nullptr;   // background colours: switch the preset to "Custom"
    bool waitRelease = true;
    int linger = 0;                  // keep swallowing clicks for a couple of frames after picking
    float color[3] = { 0, 0, 0 };
};
static Eyedropper g_eye;
static bool eyedropperActive() { return g_eye.active || g_eye.linger > 0; }
static void cancelEyedropper() { g_eye.active = false; g_eye.target = nullptr; g_eye.presetToCustom = nullptr; }

// Small square button with a pipette drawn on it.
static bool eyedropButton(const char* id, float* col, int* presetToCustom) {
    const float h = ImGui::GetFrameHeight();
    bool on = g_eye.active && g_eye.target == col;
    if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_SliderGrab]);
    bool clicked = ImGui::Button(id, ImVec2(h, h));
    if (on) ImGui::PopStyleColor();
    ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float s = (b.x - a.x);
    ImU32 ink = IM_COL32(230, 230, 230, 255);
    ImVec2 tip(a.x + s * 0.24f, b.y - s * 0.24f), top(a.x + s * 0.66f, a.y + s * 0.34f);
    dl->AddLine(tip, top, ink, 2.0f);
    dl->AddCircleFilled(ImVec2(a.x + s * 0.72f, a.y + s * 0.28f), s * 0.13f, ink);
    dl->AddLine(ImVec2(a.x + s * 0.55f, a.y + s * 0.30f), ImVec2(a.x + s * 0.70f, a.y + s * 0.45f), ink, 2.0f);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Eyedropper: click, then click any pixel on the screen.\nEsc or right-click cancels.");
    if (clicked) {
        if (on) cancelEyedropper();
        else { g_eye.active = true; g_eye.target = col; g_eye.presetToCustom = presetToCustom; g_eye.waitRelease = true; }
    }
    return clicked;
}

static bool lColor3(const char* l, float* col, int* presetToCustom = nullptr) {
    leftLabel(l);
    ImGui::PushID(l);
    bool changed = ImGui::ColorEdit3("##c", col, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
    ImVec2 colorMin = ImGui::GetItemRectMin(), colorMax = ImGui::GetItemRectMax();
    ImGui::SameLine(0, 4);
    eyedropButton("##eye", col, presetToCustom);
    ImGui::PopID();
    (void)colorMin; (void)colorMax;
    ImGui::SameLine(0, 0);
    ImGui::Dummy(ImVec2(0, ImGui::GetFrameHeight()));   // so help-on-hover follows the label, not the eyedropper
    return changed;
}

static void eyedropperUpdate() {
    if (g_eye.linger > 0) g_eye.linger--;
    if (!g_eye.active && g_eye.linger == 0) return;
    // Swallow clicks on the app while picking.
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::Begin("##eyedropper", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    ImGui::InvisibleButton("##eat", vp->Size);
    ImGui::End();
    if (!g_eye.active) return;

    POINT pt;
    GetCursorPos(&pt);
    HDC dc = GetDC(nullptr);
    COLORREF c = GetPixel(dc, pt.x, pt.y);
    ReleaseDC(nullptr, dc);
    if (c != CLR_INVALID) { g_eye.color[0] = GetRValue(c) / 255.0f; g_eye.color[1] = GetGValue(c) / 255.0f; g_eye.color[2] = GetBValue(c) / 255.0f; }

    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    ImVec2 m = ImGui::GetIO().MousePos;
    float dpi = ImGui::GetStyle().FontScaleDpi;
    ImVec2 a(m.x + 18 * dpi, m.y + 18 * dpi), b(a.x + 34 * dpi, a.y + 34 * dpi);
    fg->AddRectFilled(ImVec2(a.x - 2, a.y - 2), ImVec2(b.x + 2, b.y + 2), IM_COL32(20, 20, 20, 255), 4);
    fg->AddRectFilled(a, b, ImGui::ColorConvertFloat4ToU32(ImVec4(g_eye.color[0], g_eye.color[1], g_eye.color[2], 1)), 3);
    fg->AddText(ImVec2(b.x + 8 * dpi, a.y + 8 * dpi), IM_COL32(255, 255, 255, 230), "Click to pick  -  Esc cancels");

    bool down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    if (g_eye.waitRelease) { if (!down) g_eye.waitRelease = false; }
    else if (down) {
        if (g_eye.target) for (int i = 0; i < 3; i++) g_eye.target[i] = g_eye.color[i];
        if (g_eye.presetToCustom) *g_eye.presetToCustom = 4;
        cancelEyedropper();
        g_eye.linger = 3;
    }
    if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) || (GetAsyncKeyState(VK_RBUTTON) & 0x8000)) { cancelEyedropper(); g_eye.linger = 3; }
}

// ---------------------------------------------------------------------------
// Sections: a regular-grey header, its contents on darker grey.
// ---------------------------------------------------------------------------
static bool beginSection(const char* label, bool defaultOpen = true) {
    ImGui::PushStyleColor(ImGuiCol_Header, kSectionHeader);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, kSectionHeaderHover);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, kSectionHeaderHover);
    if (g_fontBold) ImGui::PushFont(g_fontBold, 0.0f);
    bool open = ImGui::CollapsingHeader(label, defaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : 0);
    if (g_fontBold) ImGui::PopFont();
    ImGui::PopStyleColor(3);
    if (open) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, kSectionBody);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 3.0f);
        ImGui::BeginChild(ImGui::GetID((std::string(label) + "##body").c_str()), ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    }
    return open;
}
static void endSection() {
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::Spacing();
}
static void subHeading(const char* text) {
    if (g_fontBold) ImGui::PushFont(g_fontBold, 0.0f);
    ImGui::SeparatorText(text);
    if (g_fontBold) ImGui::PopFont();
}

static void lightUI(const char* name, const char* tip, LightSettings& l) {
    ImGui::PushID(name);
    subHeading(name);
    helpMarker(tip);
    lSliderFloat("Intensity", &l.intensity, 0.0f, 10.0f, "%.2f");
    helpMarker("How bright the light is. 0 turns it off.");
    lSliderFloat("Rotation", &l.yaw, -180.0f, 180.0f, "%.0f deg");
    helpMarker("Where the light sits around the model (0 = in front).");
    lSliderFloat("Height", &l.pitch, -10.0f, 89.0f, "%.0f deg");
    helpMarker("0 = level with the model, 89 = straight overhead.");
    lColor3("Colour", l.color);
    lSliderFloat("Softness", &l.softness, 0.0f, 60.0f, "%.1f deg");
    helpMarker("Size of the light. Bigger = softer shadows (the key light's real-time shadow too; every light when ray traced).");
    ImGui::PopID();
}

// Tooltip for an icon / tool button: "Name|What it does in detail". Hover shows the name straight
// away; holding Ctrl shows the detail too.
static void iconTip(const char* tip) {
    if (!tip || !ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) return;
    const char* bar = std::strchr(tip, '|');
    std::string name = bar ? std::string(tip, bar - tip) : std::string(tip);
    ImGui::BeginTooltip();
    ImGui::TextUnformatted(name.c_str());
    if (bar && bar[1]) {
        if (ImGui::GetIO().KeyCtrl) {
            ImGui::Separator();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 22.0f);
            ImGui::TextDisabled("%s", bar + 1);
            ImGui::PopTextWrapPos();
        } else ImGui::TextDisabled("Hold Ctrl for details");
    }
    ImGui::EndTooltip();
}

// A small pill button; highlighted when "on".
static bool toolButton(const char* label, bool on, const char* tip) {
    const ImVec4 accent = ImGui::GetStyle().Colors[ImGuiCol_SliderGrab];
    if (on) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, 0.85f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(accent.x, accent.y, accent.z, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.16f, 0.16f, 0.85f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.30f, 0.30f, 0.95f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.88f, 0.89f, 0.91f, 1));
    }
    bool clicked = ImGui::Button(label);
    ImGui::PopStyleColor(3);
    iconTip(tip);
    return clicked;
}
// Pill button that opens a dropdown underneath it.
static bool toolDropdown(const char* label, const char* popupId, const char* tip) {
    std::string text = std::string(label) + chevron();
    bool open = ImGui::IsPopupOpen(popupId);
    if (toolButton(text.c_str(), open, tip)) ImGui::OpenPopup(popupId);
    ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImGui::SetNextWindowPos(ImVec2(a.x, b.y + 4));
    return ImGui::BeginPopup(popupId);
}

static void setActiveOrbit(App& app) { setViewCam(app, -1); }
static void pickFileCamera(App& app, int i) {   // look through a camera from the file
    setViewCam(app, -1);
    app.activeCamera = (i >= 0 && i < (int)app.scene.cameras.size()) ? i : -1;
}

static void frameJoint(App& app, int j) {
    if (j < 0 || j >= (int)app.scene.joints.size()) return;
    setActiveOrbit(app);
    app.orbit.target = app.nodeWorld[app.scene.joints[j].node].translation();
}


static void addCollider(App& app, int shape) {
    App::Collider c;
    c.shape = shape;
    float r = sceneRadius(app);
    c.radius = r * (shape == 0 ? 0.18f : 0.10f);
    c.halfLength = r * 0.25f;
    Vec3 p = (app.boundsMin + app.boundsMax) * 0.5f;
    p.x += r * 0.6f;
    c.xform = translation(p);
    int n = 1;
    for (const App::Collider& o : app.colliders) if (o.shape == shape) n++;
    c.name = std::string(shape == 0 ? "Sphere collider " : "Capsule collider ") + std::to_string(n);
    app.colliders.push_back(c);
    app.selKind = App::SelCollider;
    app.selIndex = (int)app.colliders.size() - 1;
    app.gizmoOp = 0;
}

static void addCameraFromView(App& app) {
    App::UserCamera c;
    if (app.activeCamera >= 0) {   // capture the FBX camera's view as an orbit
        CameraView cv = buildCamera(app, (float)app.viewportW / app.viewportH);
        Vec3 back(cv.view.m[2][0], cv.view.m[2][1], cv.view.m[2][2]);
        c.orbit = app.orbit;
        c.orbit.distance = std::max(0.1f, length(cv.position - (app.boundsMin + app.boundsMax) * 0.5f));
        c.orbit.target = cv.position - back * c.orbit.distance;
        c.orbit.yaw = std::atan2(back.x, back.z) * 180.0f / kPi;
        c.orbit.pitch = std::asin(std::clamp(back.y, -1.0f, 1.0f)) * 180.0f / kPi;
    } else c.orbit = app.orbit;
    c.name = "Camera " + std::to_string(app.userCameras.size() + 1);
    app.userCameras.push_back(c);
}

// Deletes one item. Meshes are only flagged (they're part of the loaded file), so Undo brings them back.
static void deleteOne(App& app, App::SelKind kind, int idx) {
    App::SelKind sk = app.selKind; int si = app.selIndex;
    if (kind == App::SelMesh) {
        if (idx < 0 || idx >= (int)app.scene.meshes.size()) return;
        Mesh& m = app.scene.meshes[idx];
        m.deleted = true; m.visible = false;
        if (idx < (int)app.physics.clothMeshes.size() && app.physics.clothMeshes[idx].enabled) { app.physics.clothMeshes[idx].enabled = false; }
        app.physics.markDirty();
        for (App::Group& g : app.groups)
            if (g.kind == App::GroupMeshes) g.members.erase(std::remove(g.members.begin(), g.members.end(), idx), g.members.end());
        return;
    }
    app.selKind = kind; app.selIndex = idx;
    deleteSelectedOne(app);
    app.selKind = sk; app.selIndex = si;
}
static void deleteSelected(App& app) {
    // Several picked in the Outliner (Ctrl / Shift + click): delete them all, highest index first
    static const App::SelKind kindSel[5] = { App::SelMesh, App::SelLight, App::SelCollider, App::SelSnapshot, App::SelCamera };
    if (app.multi.size() > 1 && app.multiKind >= 0 && app.multiKind < 5 && kindSel[app.multiKind] == app.selKind) {
        std::vector<int> items = app.multi;
        std::sort(items.rbegin(), items.rend());
        for (int i : items) deleteOne(app, app.selKind, i);
    } else if (app.selKind == App::SelMesh) deleteOne(app, App::SelMesh, app.selIndex);
    else { deleteSelectedOne(app); app.multi.clear(); return; }
    app.multi.clear();
    app.selKind = App::SelNone; app.selIndex = -1;
}
static void deleteSelectedOne(App& app) {
    if (app.selKind == App::SelStudioLight) {   // key / fill / rim: removed until a lighting setup or Add light brings it back
        static const int dummy = 0; (void)dummy;
        LightSettings* ls[3] = { &app.settings.key, &app.settings.fill, &app.settings.rim };
        if (app.selIndex >= 0 && app.selIndex < 3) ls[app.selIndex]->removed = true;
        app.selKind = App::SelNone; app.selIndex = -1;
        return;
    }
    if (app.selKind == App::SelSnapshot && app.selIndex >= 0 && app.selIndex < (int)app.snapshots.size()) {
        app.snapshots.erase(app.snapshots.begin() + app.selIndex);
        groupsItemRemoved(app, App::GroupSnapshots, app.selIndex);
    } else if (app.selKind == App::SelCollider && app.selIndex >= 0 && app.selIndex < (int)app.colliders.size()) {
        app.colliders.erase(app.colliders.begin() + app.selIndex);
        groupsItemRemoved(app, App::GroupColliders, app.selIndex);
    } else if (app.selKind == App::SelLight) { deleteLight(app, app.selIndex); return; }
    else if (app.selKind == App::SelCamera && app.selIndex >= 0 && app.selIndex < (int)app.userCameras.size()) {
        const int gone = app.selIndex;
        pushView(app);
        app.userCameras.erase(app.userCameras.begin() + gone);
        groupsItemRemoved(app, App::GroupCameras, gone);
        // its keys go, the later cameras' keys move down one; cuts to it go, later ones shift
        std::map<std::string, Curve> moved;
        for (auto it = app.curves.begin(); it != app.curves.end();) {
            std::string o, a; splitChan(it->first, o, a);
            if (o.rfind("ucam:", 0) == 0) {
                int i = atoi(o.c_str() + 5);
                if (i > gone) moved["ucam:" + std::to_string(i - 1) + "." + a] = std::move(it->second);
                if (i >= gone) { it = app.curves.erase(it); continue; }
            }
            ++it;
        }
        for (auto& kv : moved) app.curves[kv.first] = std::move(kv.second);
        app.cuts.erase(std::remove_if(app.cuts.begin(), app.cuts.end(), [&](const App::Cut& c) { return c.cam == gone; }), app.cuts.end());
        for (App::Cut& c : app.cuts) if (c.cam > gone && c.cam < 1000) c.cam--;
        if (app.viewCam == gone) app.viewCam = -1; else if (app.viewCam > gone) app.viewCam--;
        g_pulledCam = -2; g_keyDirty = true;
        pullView(app);
    } else if (app.selKind == App::SelGroup && app.selIndex >= 0 && app.selIndex < (int)app.groups.size()) {
        app.groups.erase(app.groups.begin() + app.selIndex);   // ungroup: the items stay
    } else if (app.selKind == App::SelClip && app.selIndex >= 0 && app.selIndex < (int)app.scene.clips.size()) {
        Scene::Op op; op.type = 5; op.path = "clip:" + app.scene.clips[app.selIndex].name; op.target = 0;
        app.scene.removeClip(app.selIndex);
        app.scene.ops.push_back(op);
        app.timeJumped = true;
    } else if (app.selKind == App::SelExtra && app.selIndex >= 0 && app.selIndex < (int)app.scene.extras.size()) {
        app.scene.extras[app.selIndex].removed = true;   // kept so Undo can bring it back
        for (Mesh& m : app.scene.meshes) if (m.owner == app.selIndex + 1) m.deleted = true;
    } else return;
    app.selKind = App::SelNone; app.selIndex = -1;
}

// Lighting setups only change lights, sky and background - the renderer (real-time / ray traced /
// stylized) and the toon look are chosen separately and stay as they are.
static void applyPreset(App& app, int which) {
    g_lastPreset = which;
    RenderSettings& s = app.settings;
    const RenderSettings keep = s;
    switch (which) {
    case 0: presetStudio(s); break;
    case 1: presetDramatic(s); break;
    case 2: presetSoft(s); break;
    case 3: presetAnime(s); break;
    case 4: presetReel(s); break;
    }
    s.mode = keep.mode; s.rayTraced = keep.rayTraced; s.clay = keep.clay; s.textures = keep.textures;
    s.wireframe = keep.wireframe; s.outline = keep.outline; s.outlineWidth = keep.outlineWidth;
    s.outlineEverywhere = keep.outlineEverywhere; s.outlineWobble = keep.outlineWobble; s.outlineWobbleScale = keep.outlineWobbleScale; s.outlineDepthThin = keep.outlineDepthThin;
    std::memcpy(s.toonRimColor, keep.toonRimColor, sizeof(s.toonRimColor)); s.rimSoftness = keep.rimSoftness;
    s.toonTwoTone = keep.toonTwoTone; std::memcpy(s.toonDeepTint, keep.toonDeepTint, sizeof(s.toonDeepTint)); s.toonDeepStart = keep.toonDeepStart;
    s.toonCastDeep = keep.toonCastDeep; s.toonColorBleed = keep.toonColorBleed;
    s.filter = keep.filter; s.filterStrength = keep.filterStrength; s.filterSize = keep.filterSize; s.filterLevels = keep.filterLevels;
    s.bloom = keep.bloom; s.bloomThreshold = keep.bloomThreshold; s.paperGrain = keep.paperGrain; s.inkTint = keep.inkTint;
    std::memcpy(s.filterTint, keep.filterTint, sizeof(s.filterTint));
    s.smear = keep.smear; s.smearStrength = keep.smearStrength; s.smearLength = keep.smearLength; s.smearThreshold = keep.smearThreshold;
    s.smearJagged = keep.smearJagged; s.smearDensity = keep.smearDensity;
    std::memcpy(s.toonShadowTint, keep.toonShadowTint, sizeof(s.toonShadowTint)); std::memcpy(s.outlineColor, keep.outlineColor, sizeof(s.outlineColor));
    s.toonBands = keep.toonBands; s.toonSoftness = keep.toonSoftness; s.toonSpecSoftness = keep.toonSpecSoftness; s.rimWidth = keep.rimWidth;
    s.skyLighting = keep.skyLighting; s.lightsFollowModel = keep.lightsFollowModel; s.lightsFollowCamera = keep.lightsFollowCamera;
    // Lighting setups change only the lights: the background, floor and its shadow stay as they are
    std::memcpy(s.bgTop, keep.bgTop, sizeof(s.bgTop)); std::memcpy(s.bgBottom, keep.bgBottom, sizeof(s.bgBottom));
    s.vignette = keep.vignette; s.bgPreset = keep.bgPreset; s.hdriBackground = keep.hdriBackground;
    std::memcpy(s.floorColor, keep.floorColor, sizeof(s.floorColor));
    s.floorStyle = keep.floorStyle; s.floorLines = keep.floorLines; s.floorPool = keep.floorPool; s.floorTile = keep.floorTile;
    s.floorFog = keep.floorFog; s.atmosphere = keep.atmosphere; s.floorMatch = keep.floorMatch;
    s.groundShadow = keep.groundShadow; s.groundShadowOpacity = keep.groundShadowOpacity; s.grid = keep.grid;
}
// One studio light back to the last preset's values (the rest of the look is left alone)
static void resetStudioLight(App& app, int i) {
    RenderSettings keep = app.settings;
    applyPreset(app, g_lastPreset);
    LightSettings fresh = i == 0 ? app.settings.key : i == 1 ? app.settings.fill : app.settings.rim;
    app.settings = keep;
    (i == 0 ? app.settings.key : i == 1 ? app.settings.fill : app.settings.rim) = fresh;
}
static const char* kFilterNames[] = { "None", "Painterly (Kuwahara)", "Halftone", "Posterize", "Ink & paper", "Comic dots" };
static const char* kPresetNames[] = { "Studio", "Dramatic", "Soft", "Anime", "Reel" };
static const int kPresetCount = 5;
static const char* kPresetTips[] = {
    "Neutral grey studio with three-point lighting.",
    "Dark, contrasty: strong key and rim, very little fill.",
    "Bright and soft: low contrast, soft shadows.",
    "Flat, bright anime lighting on a sky-coloured background (pairs well with the Stylized renderer).",
    "Game-animation reel: a lit grid floor in a navy studio."
};

// ---------------------------------------------------------------------------
// Viewport
// ---------------------------------------------------------------------------
// Shading modes (Maya's 4 / 5 / 6): 0 wireframe, 1 shaded (no textures), 2 textured
static int shadingMode(const RenderSettings& s) { return s.wireframe == 2 ? 0 : s.textures ? 2 : 1; }
static void setShadingMode(RenderSettings& s, int m) {
    if (m == 0) s.wireframe = 2;
    else { if (s.wireframe == 2) s.wireframe = 0; s.textures = m == 2; }
}
// Smooth preview (Maya's 1 / 2 / 3) on the selected mesh, or every mesh when none is selected
static void setSmoothPreview(App& app, int level) {
    if (app.selKind == App::SelMesh && app.selIndex >= 0 && app.selIndex < (int)app.scene.meshes.size()) app.scene.meshes[app.selIndex].subdivLevel = level;
    else for (Mesh& m : app.scene.meshes) m.subdivLevel = level;
}
static void setSmoothMode(App& app, int mode) {
    if (app.selKind == App::SelMesh && app.selIndex >= 0 && app.selIndex < (int)app.scene.meshes.size()) app.scene.meshes[app.selIndex].subdivMode = mode;
    else for (Mesh& m : app.scene.meshes) m.subdivMode = mode;
}

static void viewportToolbar(App& app, ImVec2 origin) {
    RenderSettings& s = app.settings;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    ImGui::SetCursorScreenPos(ImVec2(origin.x + 8 * dpi, origin.y + 8 * dpi));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 20.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10 * dpi, 3 * dpi));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4 * dpi, 4 * dpi));
    ImGui::BeginGroup();
    // Ticking items keeps these menus open so you can see each change straight away
    auto stayOpen = []() { ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false); };
    auto popStay = []() { ImGui::PopItemFlag(); };

    // ---- View: which camera, framing, lens
    std::string camLabel = app.activeCamera >= 0 ? app.scene.cameras[app.activeCamera].name : app.viewCam >= 0 && app.viewCam < (int)app.userCameras.size() ? app.userCameras[app.viewCam].name : std::string(app.orthoView ? "Ortho" : "Persp");
    if (toolDropdown(camLabel.c_str(), "##tbCam", "View: camera, orthographic, frame, lens")) {
        if (ImGui::MenuItem("Perspective (orbit camera)", nullptr, app.activeCamera < 0 && app.viewCam < 0 && !app.orthoView)) { setActiveOrbit(app); app.orthoView = false; }
        if (ImGui::MenuItem("Orthographic", "Numpad 5", app.orthoView)) { app.orthoView = !app.orthoView; app.orthoAxis = -1; setActiveOrbit(app); }
        for (int i = 0; i < (int)app.scene.cameras.size(); i++)
            if (ImGui::MenuItem(app.scene.cameras[i].name.c_str(), nullptr, app.activeCamera == i)) pickFileCamera(app, i);
        for (size_t i = 0; i < app.userCameras.size(); i++) {
            ImGui::PushID((int)i);
            if (ImGui::MenuItem(app.userCameras[i].name.c_str(), nullptr, app.viewCam == (int)i && app.activeCamera < 0)) { setViewCam(app, (int)i); app.orthoView = false; }
            ImGui::PopID();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Save current view as camera")) addCameraFromView(app);
        if (ImGui::MenuItem("Frame model", "F")) frameCamera(app);
        ImGui::SetNextItemWidth(160 * dpi);
        ImGui::SliderFloat("Lens", &app.orbit.focalLength, 12.0f, 200.0f, "%.0f mm");
        ImGui::SetNextItemWidth(160 * dpi);
        ImGui::SliderFloat("Chromatic aberration", &s.chromatic, 0.0f, 1.0f);
        ImGui::EndPopup();
    }
    ImGui::SameLine();

    // ---- Shading: how the models are drawn (like Maya's 4 / 5 / 6 and 1 / 2 / 3)
    static const char* shadeNames[] = { "Wireframe", "Shaded", "Textured" };
    if (toolDropdown(shadeNames[shadingMode(s)], "##tbShade", "Shading: wireframe / shaded / textured, smooth preview, components")) {
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6 * dpi, 3 * dpi));
        stayOpen();
        static const char* keys[] = { "4", "5", "6" };
        for (int i = 0; i < 3; i++) if (ImGui::MenuItem(shadeNames[i], keys[i], shadingMode(s) == i)) setShadingMode(s, i);
        bool wos = s.wireframe == 1;
        if (ImGui::MenuItem("Wireframe on shaded", nullptr, &wos, s.wireframe != 2)) s.wireframe = wos ? 1 : 0;
        if (s.wireframe > 0) {
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
            ImGui::SliderFloat("Wire opacity##menu", &s.wireOpacity, 0.05f, 1.0f, "%.2f");
        }
        ImGui::MenuItem("Clay (grey material)", nullptr, &s.clay);
        ImGui::Separator();
        int lvl = 0, mode = 0;
        if (app.selKind == App::SelMesh && app.selIndex >= 0) { lvl = app.scene.meshes[app.selIndex].subdivLevel; mode = app.scene.meshes[app.selIndex].subdivMode; }
        else for (const Mesh& m : app.scene.meshes) { lvl = std::max(lvl, m.subdivLevel); mode = m.subdivMode; }
        static const char* modes[] = { "Catmull-Clark", "PN triangles", "Flat" };
        char smoothLabel[96];
        snprintf(smoothLabel, sizeof(smoothLabel), "Smooth preview (%s)", app.selKind == App::SelMesh ? "selected mesh" : "all meshes");
        if (ImGui::BeginMenu(smoothLabel)) {
            stayOpen();
            if (ImGui::MenuItem("Off (base mesh)", "1", lvl == 0)) setSmoothPreview(app, 0);
            if (ImGui::MenuItem("Smooth", "2", lvl == 1)) setSmoothPreview(app, 1);
            if (ImGui::MenuItem("Smoother", "3", lvl >= 2)) setSmoothPreview(app, 2);
            ImGui::TextDisabled("Only a preview - the mesh isn't changed.");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Smoothing method")) {
            stayOpen();
        static const char* modeTips[] = { "Rounds quads like Maya's smooth preview / Marmoset's Catmull-Clark.",
                                          "Curves the surface from its normals; keeps the outline of low-poly game meshes.",
                                          "Just more triangles, same shape (for displacement)." };
            for (int i = 0; i < 3; i++) {
                if (ImGui::MenuItem(modes[i], nullptr, mode == i)) setSmoothMode(app, i);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", modeTips[i]);
            }
            ImGui::EndMenu();
        }
        ImGui::Separator();
        ImGui::TextDisabled("Modeling (selected mesh)");
        modelingMenuItems(app);
        popStay();
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }
    ImGui::SameLine();

    // ---- Renderer: real-time / ray traced / toon
    const char* styleName = s.mode == 1 ? "Stylized" : s.rayTraced ? "Ray traced" : "Real-time";
    if (toolDropdown(styleName, "##tbStyle", "Renderer: real-time, ray traced or stylized (toon)")) {
        stayOpen();
        if (ImGui::MenuItem("Real-time", nullptr, s.mode == 0 && !s.rayTraced)) { s.mode = 0; s.rayTraced = false; }
        if (ImGui::MenuItem("Ray traced", nullptr, s.mode == 0 && s.rayTraced)) { s.mode = 0; setRayTraced(app, true); }
        if (ImGui::MenuItem("Stylized (toon)", nullptr, s.mode == 1)) { s.mode = 1; s.rayTraced = false; }
        ImGui::Separator();
        ImGui::TextDisabled("Look filter");
        for (int i = 0; i < IM_ARRAYSIZE(kFilterNames); i++) if (ImGui::MenuItem(kFilterNames[i], nullptr, s.filter == i)) s.filter = i;
        ImGui::MenuItem("Outlines", nullptr, &s.outline);
        popStay();
        ImGui::EndPopup();
    }
    ImGui::SameLine();

    // ---- Lighting: lighting setups, background, what lights the model
    const char* bgNames[] = { "Dark", "Grey", "White", "Navy", "Custom", "Studio" };   // (white: older scenes)
    std::string lightLabel = std::string(kPresetNames[std::clamp(g_lastPreset, 0, kPresetCount - 1)]) + " / " + ((s.hdri && s.hdriBackground) ? "HDRI" : bgNames[std::clamp(s.bgPreset, 0, 5)]);
    if (toolDropdown(lightLabel.c_str(), "##tbBg", "Lighting setup and background (B cycles backgrounds)")) {
        ImGui::TextDisabled("Lighting setup");
        for (int i = 0; i < kPresetCount; i++) {
            if (ImGui::MenuItem(kPresetNames[i], nullptr, g_lastPreset == i)) applyPreset(app, i);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", kPresetTips[i]);
        }
        ImGui::Separator();
        stayOpen();
        ImGui::MenuItem("Sky lights the model", nullptr, &s.skyLighting);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The studio sky / floor colours add soft light.\nOff: only your lights (and an HDRI) light the model.");
        if (s.hdri) ImGui::MenuItem("HDRI as background", nullptr, &s.hdriBackground);
        if (ImGui::MenuItem("Lights follow camera", nullptr, s.lightsFollowCamera)) { s.lightsFollowCamera = !s.lightsFollowCamera; if (s.lightsFollowCamera) s.lightsFollowModel = false; }
        if (ImGui::MenuItem("Lights follow model", nullptr, s.lightsFollowModel)) { s.lightsFollowModel = !s.lightsFollowModel; if (s.lightsFollowModel) s.lightsFollowCamera = false; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The lights turn with the character (turntable / its rotation), keeping the setup.\nOff: lights stay fixed in the world.");
        ImGui::Separator();
        ImGui::TextDisabled("Background");
        const char* names[] = { "Dark", "Light grey", "Off-white", "Navy (reel)", "", "Studio (backdrop)" };
        for (int i : { 5, 0, 2, 3 }) {
            if (ImGui::MenuItem(names[i], nullptr, s.bgPreset == i && !(s.hdri && s.hdriBackground))) { setBackground(s, i); s.hdriBackground = false; }
            if (i == 5 && ImGui::IsItemHovered()) ImGui::SetTooltip("A seamless paper backdrop that curves up behind the character, and a mirror ball,\nin a dark room - like a photo studio. The backdrop catches the real shadows.");
        }
        if (s.bgPreset == 5) { bool mb = mirrorBallShown(app); if (ImGui::MenuItem("Mirror ball", nullptr, &mb)) setMirrorBall(app, mb); }
        bool floor = s.floorStyle == 1;
        if (s.bgPreset != 5 && ImGui::MenuItem("Floor", nullptr, &floor)) s.floorStyle = floor ? 1 : 0;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Endless floor that melts into the background.\nOff = invisible floor that only catches the shadow.");
        popStay();
        ImGui::SetNextItemWidth(160 * dpi);
        ImGui::SliderFloat("Atmosphere", &s.atmosphere, 0.0f, 1.0f);
        ImGui::SetNextItemWidth(160 * dpi);
        ImGui::SliderFloat("Light pool", &s.floorPool, 0.0f, 1.0f);
        ImGui::EndPopup();
    }
    ImGui::SameLine();

    // ---- Show: helpers
    if (toolDropdown("Show", "##tbShow", "Viewport helpers")) {
        stayOpen();
        ImGui::MenuItem("Helper grid", "G", &s.grid);
        ImGui::MenuItem("Joints", "J", &s.showJoints);
        ImGui::MenuItem("Joints X-ray", nullptr, &s.jointsXRay);
        ImGui::MenuItem("Light / camera icons", nullptr, &app.showIcons);
        ImGui::MenuItem("Physics colliders", nullptr, &app.physics.settings.showColliders);
        ImGui::MenuItem("Render frame", nullptr, &app.matchRenderAspect);
        popStay();
        ImGui::EndPopup();
    }
    ImGui::EndGroup();
    ImGui::PopStyleVar(3);
}

// Orientation widget (top-right): X red, Y green, Z blue. Click an axis ball to look along it.
static bool navGizmo(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool allowClick) {
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const float R = 34.0f * dpi, ball = 9.0f * dpi;
    ImVec2 c(origin.x + app.viewportW - R - 18 * dpi, origin.y + R + 18 * dpi);
    ImGuiIO& io = ImGui::GetIO();
    float mdx = io.MousePos.x - c.x, mdy = io.MousePos.y - c.y;
    bool hover = mdx * mdx + mdy * mdy < (R + ball) * (R + ball) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    dl->AddCircleFilled(c, R + ball * 0.6f, hover ? IM_COL32(255, 255, 255, 30) : IM_COL32(0, 0, 0, 40));

    struct Ax { Vec3 dir; ImU32 col; const char* label; float yaw, pitch; ImVec2 p; float z; };
    float curYaw = app.orbit.yaw;
    Ax axes[6] = {
        { Vec3(1, 0, 0),  IM_COL32(230, 70, 70, 255),  "X", 90, 0, {}, 0 },
        { Vec3(-1, 0, 0), IM_COL32(150, 60, 60, 255),  nullptr, -90, 0, {}, 0 },
        { Vec3(0, 1, 0),  IM_COL32(110, 200, 80, 255), "Y", curYaw, 90, {}, 0 },
        { Vec3(0, -1, 0), IM_COL32(80, 130, 60, 255),  nullptr, curYaw, -90, {}, 0 },
        { Vec3(0, 0, 1),  IM_COL32(80, 130, 240, 255), "Z", 0, 0, {}, 0 },
        { Vec3(0, 0, -1), IM_COL32(60, 85, 150, 255),  nullptr, 180, 0, {}, 0 },
    };
    const Mat4& v = cam.view;
    for (Ax& a : axes) {
        float vx = v.m[0][0] * a.dir.x + v.m[0][1] * a.dir.y + v.m[0][2] * a.dir.z;
        float vy = v.m[1][0] * a.dir.x + v.m[1][1] * a.dir.y + v.m[1][2] * a.dir.z;
        a.z = v.m[2][0] * a.dir.x + v.m[2][1] * a.dir.y + v.m[2][2] * a.dir.z;
        a.p = ImVec2(c.x + vx * R * 0.82f, c.y - vy * R * 0.82f);
    }
    int order[6] = { 0, 1, 2, 3, 4, 5 };
    std::sort(order, order + 6, [&](int a, int b) { return axes[a].z < axes[b].z; });   // far first
    int hot = -1;
    for (int k = 5; k >= 0 && hover; k--) {           // front-most ball under the mouse
        const Ax& a = axes[order[k]];
        float dx = io.MousePos.x - a.p.x, dy = io.MousePos.y - a.p.y;
        if (dx * dx + dy * dy < (ball + 3) * (ball + 3)) { hot = order[k]; break; }
    }
    for (int k = 0; k < 6; k++) {
        const Ax& a = axes[order[k]];
        bool pos = a.label != nullptr;
        if (pos) dl->AddLine(c, a.p, a.col, 2.0f * dpi);
        float r = pos ? ball : ball * 0.75f;
        dl->AddCircleFilled(a.p, r, a.col);
        if (order[k] == hot) dl->AddCircle(a.p, r + 1.5f, IM_COL32(255, 255, 255, 255), 0, 1.5f);
        if (pos) {
            ImVec2 ts = ImGui::CalcTextSize(a.label);
            dl->AddText(ImVec2(a.p.x - ts.x * 0.5f, a.p.y - ts.y * 0.5f), IM_COL32(20, 20, 20, 255), a.label);
        }
    }
    if (hot >= 0 && ImGui::IsWindowHovered()) {
        static const char* names[6] = { "Right view (+X)", "Left view (-X)", "Top view (+Y)", "Bottom view (-Y)", "Front view (+Z)", "Back view (-Z)" };
        ImGui::SetTooltip("%s - orthographic\nOrbit to go back to perspective", names[hot]);
    }
    if (allowClick && hot >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        app.activeCamera = -1;
        app.animFromYaw = app.orbit.yaw; app.animFromPitch = app.orbit.pitch;
        app.animToYaw = axes[hot].yaw; app.animToPitch = axes[hot].pitch;
        app.animT = 0; app.camAnim = true;
        app.orthoView = true; app.orthoAxis = hot;
        return true;
    }
    return false;
}

static void updateCameraAnim(App& app) {
    if (!app.camAnim) return;
    app.animT += ImGui::GetIO().DeltaTime / 0.25f;
    float t = std::min(app.animT, 1.0f);
    t = t * t * (3 - 2 * t);
    float dy = std::fmod(app.animToYaw - app.animFromYaw + 540.0f, 360.0f) - 180.0f;   // shortest way round
    app.orbit.yaw = app.animFromYaw + dy * t;
    app.orbit.pitch = app.animFromPitch + (app.animToPitch - app.animFromPitch) * t;
    if (app.animT >= 1.0f) app.camAnim = false;
}

// First-run card: the main workflow in four steps.
static void startCard(App& app, ImVec2 origin) {
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    ImVec2 size(440 * dpi, 0);
    ImGui::SetCursorScreenPos(ImVec2(origin.x + (app.viewportW - size.x) * 0.5f, origin.y + app.viewportH * 0.52f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.11f, 0.11f, 0.12f, 0.94f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16 * dpi, 14 * dpi));
    ImGui::BeginChild("##startcard", size, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar);
    if (g_logo) { ImGui::Image((ImTextureID)(intptr_t)g_logo, ImVec2(40 * dpi, 40 * dpi)); ImGui::SameLine(); }
    ImGui::BeginGroup();
    if (g_fontBold) ImGui::PushFont(g_fontBold, 0.0f);
    ImGui::TextUnformatted("Get started");
    if (g_fontBold) ImGui::PopFont();
    ImGui::TextDisabled("Show off a character and its animations.");
    ImGui::EndGroup();
    ImGui::Spacing();
    const char* steps[] = {
        "Import your character FBX: the mesh skinned to its joint hierarchy.",
        "Import animations onto it (Mixamo, Unreal, Maya clips) - joints match by name.",
        "Pick a look in Lights (try the Reel preset) and frame your shot.",
        "Render an MP4, a still, or a turnaround sheet in Render."
    };
    for (int i = 0; i < 4; i++) {
        ImGui::TextColored(ImVec4(1.0f, 0.62f, 0.11f, 1), "%d", i + 1);
        ImGui::SameLine();
        ImGui::TextWrapped("%s", steps[i]);
    }
    ImGui::Spacing();
    if (ImGui::Button(IL(IC_FOLDER, "Import character FBX..."))) { std::string p = openFileDialog(app.hwnd); if (!p.empty()) loadFile(app, p); }
    ImGui::SameLine();
    if (ImGui::Button("Cloth demo")) loadDemo(app, true);
    ImGui::SameLine();
    if (ImGui::Button("Hide")) app.showStartCard = false;
    ImGui::TextDisabled("Or drag & drop an .fbx / .obj onto the window.");
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

static void addMenuItems(App& app);
static void aimLight(App& app, ExtraLight& l);
static void importAnimationForDialog(App& app, int k);
static void deleteSelected(App& app);
static int lightIcon(int t);
static bool inMulti(const App& app, int kind, int idx);
// A mesh that cloth / hair collide with by its real surface (Physics > Colliders > Meshes)
static bool isMeshCollider(const App& app, int mi) { return mi >= 0 && mi < (int)app.physics.meshColliders.size() && app.physics.meshColliders[mi]; }
static void setMeshCollider(App& app, int mi, bool on) {
    if (mi < 0 || mi >= (int)app.scene.meshes.size()) return;
    if (app.physics.meshColliders.size() < app.scene.meshes.size()) app.physics.meshColliders.resize(app.scene.meshes.size(), 0);
    app.physics.meshColliders[mi] = on ? 1 : 0;
    showToast(app, on ? "Cloth and hair now collide with " + app.scene.meshes[mi].name : app.scene.meshes[mi].name + " is no longer a cloth collider");
}
extern const char* kRoleNames[];
static void setMeshRole(App& app, int mi, int role);
static void markingMenuPress(App& app, ImVec2 at);
static void markingMenu(App& app);
static void frameSelected(App& app);
// Right-click in the viewport: what you can do with the thing under the mouse
static void viewportContextMenu(App& app) {
    if (!ImGui::BeginPopup("##vpctx")) return;
    Scene& sc = app.scene;
    switch (app.selKind) {
    case App::SelMesh: {
        if (app.selIndex < 0 || app.selIndex >= (int)sc.meshes.size()) break;
        Mesh& m = sc.meshes[app.selIndex];
        ImGui::TextDisabled("%s", m.name.c_str());
        modelingMenuItems(app);   // Object / Vertex / Edge / Face and the tools (Maya)
        ImGui::Separator();
        if (ImGui::MenuItem("Frame", "F")) frameSelected(app);
        if (ImGui::MenuItem("Hide")) m.visible = false;
        if (ImGui::MenuItem(m.locked ? "Unlock" : "Lock (can't be clicked)")) m.locked = !m.locked;
        if (ImGui::BeginMenu("Smooth preview")) {
            if (ImGui::MenuItem("Off", "1", m.subdivLevel == 0)) setSmoothPreview(app, 0);
            if (ImGui::MenuItem("Smooth", "2", m.subdivLevel == 1)) setSmoothPreview(app, 1);
            if (ImGui::MenuItem("Smoother", "3", m.subdivLevel >= 2)) setSmoothPreview(app, 2);
            ImGui::EndMenu();
        }
        if (!m.parts.empty() && ImGui::MenuItem("Edit its material")) { app.showMaterials = true; app.selMaterial = m.parts[0].material; }
        ImGui::Separator();
        bool isCloth = app.selIndex < (int)app.physics.clothMeshes.size() && app.physics.clothMeshes[app.selIndex].enabled;
        if (!isCloth && ImGui::MenuItem("Convert to cloth")) makeMeshCloth(app, app.selIndex);
        { bool mc = isMeshCollider(app, app.selIndex); if (!isCloth && ImGui::MenuItem("Cloth collider (this mesh's surface)", nullptr, mc)) setMeshCollider(app, app.selIndex, !mc); }
        if (ImGui::BeginMenu("Type")) {
            for (int r = 0; r < 5; r++) if (ImGui::MenuItem(kRoleNames[r], nullptr, app.scene.meshes[app.selIndex].role == r)) setMeshRole(app, app.selIndex, r);
            ImGui::EndMenu();
        }
        if (isCloth && ImGui::MenuItem("Stop simulating as cloth")) { app.physics.clothMeshes[app.selIndex].enabled = false; app.physics.markDirty(); }
        if (m.skinned && ImGui::MenuItem("Paint cloth weights")) startPaint(app, app.selIndex);
        if (ImGui::MenuItem("Paint smear mask")) startPaint(app, app.selIndex, 1);
        if (m.skinned && ImGui::MenuItem("Paint skin weights")) startPaint(app, app.selIndex, 2);
        if (!m.skinned && !sc.joints.empty() && ImGui::MenuItem("Bind skin (to the skeleton)")) { app.showRigging = true; bindSkin(app, app.selIndex); }
        if (!m.skinned && !sc.joints.empty()) ImGui::TextDisabled("Follow a joint: in its details (Outliner).");
        ImGui::Separator();
        if (ImGui::MenuItem("Delete", "Del")) deleteSelected(app);
        break;
    }
    case App::SelLight: {
        if (app.selIndex < 0 || app.selIndex >= app.settings.lightCount) break;
        ExtraLight& l = app.settings.lights[app.selIndex];
        ImGui::TextDisabled("%s", l.name);
        if (ImGui::BeginMenu("Type")) {
            const char* names[] = { "Sun (directional)", "Spot", "Point", "Area (soft panel)" };
            const int order[] = { LightOmni, LightSpot, LightDirectional, LightArea };
            for (int t : order) if (ImGui::MenuItem(names[t], nullptr, l.type == t)) { l.type = t; if (t == LightArea && l.radius < 0.1f) l.radius = 0.5f; }
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem(l.enabled ? "Turn off" : "Turn on")) l.enabled = !l.enabled;
        if (ImGui::MenuItem("Aim at the model")) aimLight(app, l);
        ImGui::Separator();
        if (ImGui::MenuItem("Delete", "Del")) deleteSelected(app);
        break;
    }
    case App::SelExtra:
        if (app.selIndex < 0 || app.selIndex >= (int)sc.extras.size()) break;
        ImGui::TextDisabled("%s", sc.extras[app.selIndex].name.c_str());
        if (ImGui::MenuItem("Import animation onto it...")) importAnimationForDialog(app, app.selIndex);
        if (ImGui::MenuItem("Remove from the scene", "Del")) deleteSelected(app);
        break;
    case App::SelCollider:
        ImGui::TextDisabled("Collider");
        if (ImGui::MenuItem("Delete", "Del")) deleteSelected(app);
        break;
    default:
        if (ImGui::BeginMenu("Add")) { addMenuItems(app); ImGui::EndMenu(); }
        if (ImGui::MenuItem("Frame everything", "F")) frameCamera(app);
        if (ImGui::MenuItem("Show everything")) for (Mesh& m : sc.meshes) m.visible = true;
        break;
    }
    ImGui::EndPopup();
}

static void viewportWindow(App& app) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin(IL(IC_VIEW, "Viewport###viewport"), nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    ImVec2 avail = ImGui::GetContentRegionAvail();
    ImVec2 origin = ImGui::GetCursorScreenPos();
    ImVec2 size = avail;
    if (app.matchRenderAspect) {
        float aspect = (float)app.exportW / app.exportH;
        if (avail.x / std::max(1.0f, avail.y) > aspect) size.x = avail.y * aspect; else size.y = avail.x / aspect;
        origin.x += (avail.x - size.x) * 0.5f;
        origin.y += (avail.y - size.y) * 0.5f;
    }
    app.viewportW = std::max(16, (int)size.x);
    app.viewportH = std::max(16, (int)size.y);
    app.renderer.ensureTarget(app.viewportRT, app.viewportW, app.viewportH, app.settings.msaa);
    updateCameraAnim(app);

    // ImGuizmo only grabs the mouse when no ImGui item is hovered. So while the mouse is over the
    // gizmo, the viewport's click-catcher steps aside (a plain Dummy) and the gizmo gets the click.
    static bool cameraDrag = false;
    static ImVec2 pressPos;
    ImVec2 vpMax(origin.x + app.viewportW, origin.y + app.viewportH);
    ImGui::SetCursorScreenPos(origin);
    bool hovered, active;
    if (app.gizmoHot) {
        ImGui::Dummy(ImVec2((float)app.viewportW, (float)app.viewportH));
        hovered = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(origin, vpMax);
        active = false;
    } else {
        ImGui::SetNextItemAllowOverlap(); // let the toolbar on top take clicks
        ImGui::InvisibleButton("##viewport", ImVec2((float)app.viewportW, (float)app.viewportH),
                               ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        hovered = ImGui::IsItemHovered();
        active = ImGui::IsItemActive();
        if (ImGui::BeginDragDropTarget()) {   // a material dragged from the Materials panel: onto the part under the mouse
            if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("STAGER_MAT")) {
                const int mat = *(const int*)pl->Data;
                CameraView pc = buildCamera(app, (float)app.viewportW / app.viewportH);
                ImVec2 mp = ImGui::GetIO().MousePos;
                float nx = (mp.x - origin.x) / app.viewportW * 2.0f - 1.0f, ny = 1.0f - (mp.y - origin.y) / app.viewportH * 2.0f;
                int inst = -1, mesh = -1;
                pick(app, pc, nx, ny, inst, mesh);
                if (mesh >= 0 && mat >= 0 && mat < (int)app.scene.materials.size()) assignDroppedMaterial(app, mesh, mat, ImGui::GetIO().KeyShift ? -1 : (int)g_pickIndex);
            }
            if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("STAGER_PRESET")) {   // a preset: a new material for that object
                const int preset = *(const int*)pl->Data;
                CameraView pc = buildCamera(app, (float)app.viewportW / app.viewportH);
                ImVec2 mp = ImGui::GetIO().MousePos;
                float nx = (mp.x - origin.x) / app.viewportW * 2.0f - 1.0f, ny = 1.0f - (mp.y - origin.y) / app.viewportH * 2.0f;
                int inst = -1, mesh = -1;
                pick(app, pc, nx, ny, inst, mesh);
                if (mesh >= 0) dropPreset(app, mesh, preset, ImGui::GetIO().KeyShift ? -1 : (int)g_pickIndex);
            }
            ImGui::EndDragDropTarget();
        }
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (app.viewportRT.colorSRV) dl->AddImage((ImTextureID)(intptr_t)app.viewportRT.colorSRV, origin, vpMax);

    // ---- Gizmo on the selected object
    CameraView cam = buildCamera(app, (float)app.viewportW / app.viewportH);
    Mat4* xform = nullptr;
    Mat4 anchor;
    ImGuizmo::SetDrawlist(dl);
    ImGuizmo::SetRect(origin.x, origin.y, (float)app.viewportW, (float)app.viewportH);
    ImGuizmo::SetOrthographic(cam.ortho);
    bool hasGizmo = app.gizmoOp != 3 && !app.paint.active && !modelingActive() && g_rig.sel < 0 && !rbGuideSelected() && g_selSocket < 0 && selectionMatrices(app, xform, anchor);
    ImGuiIO& gio = ImGui::GetIO();
    const bool typing = gio.WantTextInput;
    const bool pivotEdit = (app.pivotMode || (!typing && ImGui::IsKeyDown(ImGuiKey_D))) &&
                           (app.selKind == App::SelMesh || app.selKind == App::SelCharacter || app.selKind == App::SelSnapshot);
    const bool snapG = app.snapGrid || (!typing && ImGui::IsKeyDown(ImGuiKey_X));
    const bool snapV = app.snapVertex || (!typing && ImGui::IsKeyDown(ImGuiKey_V));
    ImGuizmo::SetGizmoSizeClipSpace(app.gizmoSize);
    if (hasGizmo) {
        float view[16], proj[16], m[16];
        toGL(cam.view, view);
        toGL(cam.proj, proj);
        toGL(*xform * anchor, m);   // the gizmo shows Xform * anchor
        int opIdx = (pivotEdit || app.selKind == App::SelLight) ? 0 : app.gizmoOp;
        ImGuizmo::OPERATION op = opIdx == 0 ? ImGuizmo::TRANSLATE : opIdx == 1 ? ImGuizmo::ROTATE : ImGuizmo::SCALE;
        ImGuizmo::MODE mode = (app.gizmoLocal || opIdx == 2) ? ImGuizmo::LOCAL : ImGuizmo::WORLD;
        float snap[3] = { app.snapStep, app.snapStep, app.snapStep };
        if (opIdx == 1) snap[0] = snap[1] = snap[2] = app.rotSnap;
        if (opIdx == 2) snap[0] = snap[1] = snap[2] = 0.1f;
        if (ImGuizmo::Manipulate(view, proj, op, mode, m, nullptr, snapG ? snap : nullptr)) {
            Mat4 nm = fromGL(m);
            if (opIdx == 0 && snapG && app.snapAbsolute)   // land exactly on grid lines, not just in steps
                for (int k = 0; k < 3; k++) nm.m[k][3] = std::round(nm.m[k][3] / app.snapStep) * app.snapStep;
            if (opIdx == 0 && snapV) {   // jump to the vertex under the mouse (Maya's V)
                int exInst = -2, exMesh = -1;
                if (app.selKind == App::SelMesh) { exInst = 0; exMesh = app.selIndex; }
                else if (app.selKind == App::SelCharacter) exInst = 0;
                else if (app.selKind == App::SelSnapshot) exInst = 1 + app.selIndex;
                Vec3 v;
                if (nearestVertex(app, cam, origin, gio.MousePos, exInst, exMesh, v)) { nm.m[0][3] = v.x; nm.m[1][3] = v.y; nm.m[2][3] = v.z; }
            }
            if (pivotEdit) {
                Vec3 local = inverse(*xform).transformPoint(nm.translation());
                Vec3 old = anchor.translation();
                if (app.selKind == App::SelMesh) app.scene.meshes[app.selIndex].pivotOffset += local - old;
                else if (app.selKind == App::SelCharacter) app.turntablePivot = local;
                else if (app.selKind == App::SelSnapshot) app.snapshots[app.selIndex].center = local;
            } else {
                Mat4 before = *xform;
                *xform = nm * inverse(anchor);
                if (app.selKind == App::SelGroup) applyGroupDelta(app, *xform * inverse(before));
                else applyMultiDelta(app, *xform * inverse(before));
                if (app.selKind == App::SelLight || app.selKind == App::SelStudioLight) lightFromGizmo(app);
            }
        }
    }
    bool gizmoBusy = hasGizmo && (ImGuizmo::IsUsing() || ImGuizmo::IsOver());
    app.gizmoHot = (gizmoBusy || g_overlayGizmoBusy) && !cameraDrag && hovered;
    g_overlayGizmoBusy = false;

    ImGuiIO& io = ImGui::GetIO();
    bool navHit = navGizmo(app, dl, origin, cam, hovered && !gizmoBusy);
    navHit |= paintViewport(app, dl, origin, cam, hovered && !navHit);
    navHit |= modelViewport(app, dl, origin, cam, hovered && !navHit);
    navHit |= guideViewport(app, dl, origin, cam, hovered && !navHit);
    navHit |= socketOverlay(app, dl, origin, cam, hovered && !navHit);
    navHit |= rigViewport(app, dl, origin, cam, hovered && !navHit);
    navHit |= physicsOverlay(app, dl, origin, cam, hovered && !navHit);
    if (!app.job.active) cameraOverlay(app, dl, origin, cam);
    componentOverlay(app, dl, origin, cam);
    navHit |= sceneIcons(app, dl, origin, cam, hovered && !gizmoBusy && !navHit);

    // ---- Ctrl + left drag: grab cloth / hair and pull it
    auto rayAtMouse = [&](Vec3& o, Vec3& d) {
        float nx = (io.MousePos.x - origin.x) / app.viewportW * 2.0f - 1.0f;
        float ny = 1.0f - (io.MousePos.y - origin.y) / app.viewportH * 2.0f;
        mouseRay(cam, nx, ny, o, d);
    };
    if (!app.grabbing && hovered && !gizmoBusy && !navHit && io.KeyCtrl && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        Vec3 o, d;
        rayAtMouse(o, d);
        if (app.physics.beginGrab(o, d, sceneRadius(app) * 0.08f)) app.grabbing = true;
    }
    if (app.grabbing) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) { Vec3 o, d; rayAtMouse(o, d); app.physics.updateGrab(o, d); }
        else { app.physics.endGrab(); app.grabbing = false; }
    }

    // ---- Mouse (Maya + Blender): click = select, drag = box select, Alt+LMB or MMB = orbit,
    //      Alt+MMB or Shift+MMB = pan, RMB / Alt+RMB = dolly, wheel = zoom, Shift+LMB drag = key light
    OrbitCamera& o = app.orbit;
    static bool boxSel = false;
    if (hovered && !gizmoBusy && !navHit && !app.grabbing &&
        (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
        cameraDrag = true;
        pressPos = io.MousePos;
        boxSel = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt && !io.KeyShift;
    }
    auto toScreen = [&](const Vec3& p, ImVec2& out) {
        Mat4 vp = cam.proj * cam.view;
        float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
        float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
        float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
        if (w <= 1e-6f) return false;
        out = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
        return true;
    };
    const float dragDist2 = (io.MousePos.x - pressPos.x) * (io.MousePos.x - pressPos.x) + (io.MousePos.y - pressPos.y) * (io.MousePos.y - pressPos.y);
    if (cameraDrag && boxSel && ImGui::IsMouseDown(ImGuiMouseButton_Left) && dragDist2 >= 16.0f) {   // the selection rectangle
        ImVec2 a(std::min(pressPos.x, io.MousePos.x), std::min(pressPos.y, io.MousePos.y)), b(std::max(pressPos.x, io.MousePos.x), std::max(pressPos.y, io.MousePos.y));
        dl->AddRectFilled(a, b, IM_COL32(90, 150, 255, 40));
        dl->AddRect(a, b, IM_COL32(120, 170, 255, 200), 0, 0, 1.0f);
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
        if (cameraDrag && boxSel && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && dragDist2 >= 16.0f) {
            // Box select: meshes with any vertex inside the box (else lights, colliders, snapshots)
            ImVec2 a(std::min(pressPos.x, io.MousePos.x), std::min(pressPos.y, io.MousePos.y)), b(std::max(pressPos.x, io.MousePos.x), std::max(pressPos.y, io.MousePos.y));
            auto inside = [&](const Vec3& p) { ImVec2 sp; return toScreen(p, sp) && sp.x >= a.x && sp.x <= b.x && sp.y >= a.y && sp.y <= b.y; };
            std::vector<int> hit;
            int kind = App::GroupMeshes;
            forEachPosedMesh(app, [&](int inst, int mi, const std::vector<Vec3>& pos) {
                if (inst != 0 || app.scene.meshes[mi].locked || app.scene.meshes[mi].deleted) return;
                if (std::find(hit.begin(), hit.end(), mi) != hit.end()) return;
                size_t step = std::max<size_t>(1, pos.size() / 400);
                for (size_t v = 0; v < pos.size(); v += step) if (inside(pos[v])) { hit.push_back(mi); return; }
            });
            if (hit.empty()) {
                kind = App::GroupLights;
                for (int i = 0; i < app.settings.lightCount; i++) {
                    const ExtraLight& l = app.settings.lights[i];
                    Vec3 p = l.type == LightDirectional ? sunHandlePos(app, yawPitchDir(l.yaw, l.pitch)) : Vec3(l.pos[0], l.pos[1], l.pos[2]);
                    if (inside(p)) hit.push_back(i);
                }
            }
            if (hit.empty()) {
                kind = App::GroupColliders;
                for (int i = 0; i < (int)app.colliders.size(); i++)
                    if (app.colliders[i].linkedMesh < 0 && inside(colliderWorld(app, app.colliders[i]).a)) hit.push_back(i);
            }
            if (hit.empty()) {
                kind = App::GroupSnapshots;
                for (int i = 0; i < (int)app.snapshots.size(); i++)
                    if (inside(app.snapshots[i].root.transformPoint(app.snapshots[i].center))) hit.push_back(i);
            }
            static const App::SelKind kindSel[4] = { App::SelMesh, App::SelLight, App::SelCollider, App::SelSnapshot };
            if (io.KeyCtrl && app.multiKind == kind) {   // Ctrl + box: add to the selection
                for (int h : hit) if (std::find(app.multi.begin(), app.multi.end(), h) == app.multi.end()) app.multi.push_back(h);
                if (!hit.empty()) { int keep = app.selKind == kindSel[kind] ? app.selIndex : hit[0]; selectItem(app, kindSel[kind], keep); }
            } else if (hit.empty()) {
                if (!io.KeyCtrl) { selectItem(app, App::SelNone, -1); app.multi.clear(); }
            } else {
                selectItem(app, kindSel[kind], hit[0]);
                app.multi = hit; app.multiKind = kind;
            }
        } else if (cameraDrag && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !io.KeyShift && !io.KeyAlt && !io.KeyCtrl && dragDist2 < 16.0f) {
            // A click that didn't drag = pick (colliders first if they're closer)
            float nx = (io.MousePos.x - origin.x) / app.viewportW * 2.0f - 1.0f;
            float ny = 1.0f - (io.MousePos.y - origin.y) / app.viewportH * 2.0f;
            int inst, mesh;
            pick(app, cam, nx, ny, inst, mesh);
            float meshT = g_pickDistance;
            Vec3 ro, rd;
            mouseRay(cam, nx, ny, ro, rd);
            int col = -1;
            float colT = 1e30f;
            for (int i = 0; i < (int)app.colliders.size(); i++) {
                if (!app.colliders[i].enabled || app.colliders[i].linkedMesh >= 0) continue;
                float t;
                if (rayCapsule(ro, rd, colliderWorld(app, app.colliders[i]), t) && t < colT) { colT = t; col = i; }
            }
            app.multi.clear();
            if (col >= 0 && colT < meshT) selectItem(app, App::SelCollider, col);
            else if (inst == 0) selectItem(app, App::SelMesh, mesh);
            else if (inst > 0) selectItem(app, App::SelSnapshot, inst - 1);
            else selectItem(app, App::SelNone, -1);
        } else if (false) {   // (right-click is the marking menu now: see markingMenuPress below)
            const float dpi = ImGui::GetStyle().FontScaleDpi;
            int light = -1; float best = 18.0f * dpi;
            for (int i = 0; i < app.settings.lightCount; i++) {
                const ExtraLight& l = app.settings.lights[i];
                Vec3 p = l.type == LightDirectional ? sunHandlePos(app, yawPitchDir(l.yaw, l.pitch)) : Vec3(l.pos[0], l.pos[1], l.pos[2]);
                ImVec2 sp;
                if (toScreen(p, sp)) { float d = std::hypot(sp.x - io.MousePos.x, sp.y - io.MousePos.y); if (d < best) { best = d; light = i; } }
            }
            if (light >= 0) selectItem(app, App::SelLight, light);
            else {
                float nx = (io.MousePos.x - origin.x) / app.viewportW * 2.0f - 1.0f;
                float ny = 1.0f - (io.MousePos.y - origin.y) / app.viewportH * 2.0f;
                int inst, mesh;
                pick(app, cam, nx, ny, inst, mesh);
                if (inst == 0 && mesh >= 0) {
                    const int owner = app.scene.meshes[mesh].owner;
                    if (!inMulti(app, App::GroupMeshes, mesh)) { app.multi.clear(); selectItem(app, App::SelMesh, mesh); }
                    (void)owner;
                } else if (inst > 0) selectItem(app, App::SelSnapshot, inst - 1);
                else { app.multi.clear(); selectItem(app, App::SelNone, -1); }
            }
            ImGui::OpenPopup("##vpctx");
        }
        cameraDrag = false;
        boxSel = false;
    }
    // ---- Right mouse (Maya): press and hold = marking menu for what's under the mouse; a quick click = the full menu
    if (hovered && !gizmoBusy && !navHit && !app.grabbing && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        const float dpi = ImGui::GetStyle().FontScaleDpi;
        int light = -1; float best = 18.0f * dpi;
        for (int i = 0; i < app.settings.lightCount; i++) {
            const ExtraLight& l = app.settings.lights[i];
            Vec3 p = l.type == LightDirectional ? sunHandlePos(app, yawPitchDir(l.yaw, l.pitch)) : Vec3(l.pos[0], l.pos[1], l.pos[2]);
            ImVec2 sp;
            if (toScreen(p, sp)) { float d = std::hypot(sp.x - io.MousePos.x, sp.y - io.MousePos.y); if (d < best) { best = d; light = i; } }
        }
        if (light >= 0) selectItem(app, App::SelLight, light);
        else if (!(modelingActive() && app.selKind == App::SelMesh)) {   // (in component modes the mesh stays selected)
            float nx = (io.MousePos.x - origin.x) / app.viewportW * 2.0f - 1.0f;
            float ny = 1.0f - (io.MousePos.y - origin.y) / app.viewportH * 2.0f;
            int inst, mesh;
            pick(app, cam, nx, ny, inst, mesh);
            if (inst == 0 && mesh >= 0) { if (!inMulti(app, App::GroupMeshes, mesh)) { app.multi.clear(); selectItem(app, App::SelMesh, mesh); } }
            else if (inst > 0) selectItem(app, App::SelSnapshot, inst - 1);
            // empty space: keep the selection (its menu still applies, like Maya)
        }
        markingMenuPress(app, io.MousePos);
    }
    markingMenu(app);
    viewportContextMenu(app);
    // Shift+A: the Add menu at the mouse (Blender)
    if (hovered && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_A, false) && !io.WantTextInput) ImGui::OpenPopup("##shiftA");
    if (ImGui::BeginPopup("##shiftA")) {
        ImGui::TextDisabled("Add");
        ImGui::Separator();
        addMenuItems(app);
        ImGui::EndPopup();
    }
    if (cameraDrag && !boxSel && active && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
        const bool lmb = ImGui::IsMouseDown(ImGuiMouseButton_Left), mmb = ImGui::IsMouseDown(ImGuiMouseButton_Middle), rmb = ImGui::IsMouseDown(ImGuiMouseButton_Right);
        if (lmb && io.KeyShift && !io.KeyAlt) {
            app.settings.key.yaw += io.MouseDelta.x * 0.4f;
            if (app.settings.key.yaw > 180) app.settings.key.yaw -= 360;
            if (app.settings.key.yaw < -180) app.settings.key.yaw += 360;
        } else {
            if (app.activeCamera >= 0) app.activeCamera = -1; // take over from the FBX camera
            app.camAnim = false;
            const bool orbit = (lmb && io.KeyAlt) || (mmb && !io.KeyAlt && !io.KeyShift);
            const bool pan = mmb && (io.KeyAlt || io.KeyShift);
            if (orbit) {
                if (app.orthoAxis >= 0) { app.orthoView = false; app.orthoAxis = -1; }   // orbiting leaves the axis view
                o.yaw -= io.MouseDelta.x * 0.3f * app.orbitSpeed;
                o.pitch = std::clamp(o.pitch + io.MouseDelta.y * 0.3f * app.orbitSpeed, -89.0f, 89.0f);
            } else if (pan) {
                float yaw = o.yaw * kPi / 180.0f, pitch = o.pitch * kPi / 180.0f;
                Vec3 fwd(-std::cos(pitch) * std::sin(yaw), -std::sin(pitch), -std::cos(pitch) * std::cos(yaw));
                Vec3 right(std::cos(yaw), 0, -std::sin(yaw));   // works looking straight down too
                Vec3 up = cross(right, fwd);
                float k = o.distance * 2.0f * std::tan(fovFromFocal(o.focalLength) * 0.5f) / app.viewportH;
                o.target += right * (-io.MouseDelta.x * k) + up * (io.MouseDelta.y * k);
            } else if (rmb && io.KeyAlt) {   // (plain RMB opens the marking menu, like Maya)
                o.distance *= std::exp(-(io.MouseDelta.x + io.MouseDelta.y) * 0.005f * app.zoomSpeed);
            }
        }
    }
    if (hovered && io.MouseWheel != 0) {
        if (app.activeCamera >= 0) app.activeCamera = -1;
        o.distance *= std::pow(0.88f, io.MouseWheel * app.zoomSpeed);
    }
    o.distance = std::max(o.distance, 1e-4f);

    // ---- Overlays
    viewportToolbar(app, origin);
    paintPanel(app, origin);
    {   // status line, bottom left
        std::string status;
        if (app.grabbing) status = "Pulling cloth / hair - release to let go";
        else if (pivotEdit && hasGizmo) status = "Editing the pivot (D)";
        else if (app.settings.rayTraced && app.settings.mode == 0) {
            char buf[160];
            if (!app.renderer.rtError().empty()) snprintf(buf, sizeof(buf), "Ray tracing unavailable");
            else snprintf(buf, sizeof(buf), "Ray traced  %d / %d samples%s", app.renderer.rtSampleCount(), app.settings.rtMaxSamples,
                          app.renderer.rtSampleCount() >= app.settings.rtMaxSamples ? "  (done)" : "");
            status = buf;
        }
        if (app.orthoView && app.activeCamera < 0) {
            static const char* names[6] = { "Right", "Left", "Top", "Bottom", "Front", "Back" };
            std::string v = app.orthoAxis >= 0 ? std::string(names[app.orthoAxis]) + " (orthographic)" : "Orthographic";
            status = status.empty() ? v : v + "   " + status;
        }
        if (snapG && !typing) status += status.empty() ? "Grid snap" : "   Grid snap";
        if (snapV && !typing) status += status.empty() ? "Vertex snap" : "   Vertex snap";
        if (!status.empty()) {
            ImVec2 p(origin.x + 12, vpMax.y - ImGui::GetFontSize() - 12);
            ImVec2 ts = ImGui::CalcTextSize(status.c_str());
            dl->AddRectFilled(ImVec2(p.x - 6, p.y - 3), ImVec2(p.x + ts.x + 6, p.y + ts.y + 3), IM_COL32(0, 0, 0, 120), 4);
            dl->AddText(p, IM_COL32(255, 210, 120, 235), status.c_str());
        }
    }
    if (app.showStartCard && app.scene.path.empty() && app.scene.displayName == "Demo spheres") startCard(app, origin);
    if (ImGui::GetTime() < app.toastUntil && !app.toast.empty()) {
        ImVec2 ts = ImGui::CalcTextSize(app.toast.c_str());
        ImVec2 p(origin.x + (app.viewportW - ts.x) * 0.5f, vpMax.y - ts.y - 40);
        dl->AddRectFilled(ImVec2(p.x - 12, p.y - 6), ImVec2(p.x + ts.x + 12, p.y + ts.y + 6), IM_COL32(20, 20, 20, 210), 6);
        dl->AddText(p, IM_COL32(255, 255, 255, 240), app.toast.c_str());
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// Outliner
// ---------------------------------------------------------------------------






// ---------------------------------------------------------------------------
// Lights (look)
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Materials
// ---------------------------------------------------------------------------
static void textureSlot(App& app, Material& m, const char* label, int slot, bool srgb, const char* tip) {
    Scene& sc = app.scene;
    int& t = slot == TexBase ? m.texture : m.tex[slot];
    leftLabel(label);
    ImGui::PushID(label);
    bool has = t >= 0 && t < (int)sc.textures.size();
    // single-value maps can read any channel (packed textures, or e.g. roughness in an alpha)
    const bool oneValue = slot == TexRoughness || slot == TexMetallic || slot == TexAO || slot == TexOpacity || slot == TexTranslucency || slot == TexSheen;
    const float chanW = (has && oneValue) ? ImGui::GetFontSize() * 2.6f + ImGui::GetStyle().ItemSpacing.x : 0.0f;
    float clearW = has ? ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x : 0.0f;
    std::string name = has ? sc.textures[t].name : std::string("None - click to pick");
    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
    if (!has) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
    bool click = ImGui::Button((name + "##pick").c_str(), ImVec2(std::max(40.0f, ImGui::GetContentRegionAvail().x - clearW - chanW), 0));
    if (!has) ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
        ImGui::SetTooltip("%s\n\n%s", has ? (sc.textures[t].path.empty() ? sc.textures[t].name.c_str() : sc.textures[t].path.c_str()) : "Click to load an image (PNG, JPG, TGA, BMP, PSD) or reuse one already loaded.", tip);
    if (click) ImGui::OpenPopup("##texpick");
    if (ImGui::BeginPopup("##texpick")) {
        if (ImGui::MenuItem("Load an image...")) {
            std::string p = openImageDialog(app.hwnd);
            if (!p.empty()) {
                std::string err;
                int idx = sc.addTextureFromFile(p, srgb, err);
                if (idx < 0) app.message = err;
                else {
                    t = idx;
                    if (slot == TexBase) m.tex[TexBase] = idx;
                    m.useTexture = true;   // maps only work with "Use maps" on
                    app.renderer.uploadNewTextures(sc);
                }
            }
        }
        if (!sc.textures.empty()) {
            ImGui::Separator();
            ImGui::TextDisabled("Already loaded (use another channel of the same image):");
            for (int i = 0; i < (int)sc.textures.size(); i++) {
                ImGui::PushID(i);
                if (ImGui::MenuItem(sc.textures[i].name.c_str(), nullptr, t == i)) {
                    t = i;
                    if (slot == TexBase) m.tex[TexBase] = i;
                    m.useTexture = true;
                }
                ImGui::PopID();
            }
        }
        ImGui::EndPopup();
    }
    if (has && oneValue) {
        ImGui::SameLine();
        static const char* ch[] = { "R", "G", "B", "A" };
        int c = m.texChannel[slot] & 3;
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 2.6f);
        if (ImGui::BeginCombo("##ch", ch[c], ImGuiComboFlags_NoArrowButton)) {
            for (int k = 0; k < 4; k++) if (ImGui::Selectable(ch[k], c == k)) m.texChannel[slot] = (uint8_t)k;
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Which channel of the image to read: red, green, blue or alpha.");
    }
    if (has) {
        ImGui::SameLine();
        if (ImGui::Button("x", ImVec2(ImGui::GetFrameHeight(), 0))) { t = -1; if (slot == TexBase) m.tex[TexBase] = -1; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Remove this map");
    }
    ImGui::PopID();
    g_labelPending = false;
}

// ---------------------------------------------------------------------------
// Timeline
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// Icons (3D-looking, from assets/make_icons.py)
// ---------------------------------------------------------------------------
static void iconUV(int id, ImVec2& a, ImVec2& b) {
    int c = id % kIconCols, r = id / kIconCols;
    a = ImVec2((float)c / kIconCols, (float)r / kIconRows);
    b = ImVec2((float)(c + 1) / kIconCols, (float)(r + 1) / kIconRows);
}
static void iconImage(int id, float size) {
    if (!g_iconTex) { ImGui::Dummy(ImVec2(size, size)); return; }
    ImVec2 a, b;
    iconUV(id, a, b);
    ImGui::Image((ImTextureID)(intptr_t)g_iconTex, ImVec2(size, size), a, b);
}

// ---------------------------------------------------------------------------
// Viewport icons: lights, colliders and saved cameras get the same icon as in the Outliner
// (click it to select), and whatever you select flashes its icon for a moment.
// ---------------------------------------------------------------------------
static int lightIcon(int t) { return t == LightSpot ? Icon_spot : t == LightOmni ? Icon_omni : t == LightArea ? Icon_area : Icon_sun; }
static int selectionIcon(const App& app) {
    switch (app.selKind) {
    case App::SelCharacter: case App::SelExtra: return Icon_character;
    case App::SelMesh: return app.physics.clothVertices(app.selIndex) ? Icon_cloth : Icon_mesh;
    case App::SelSnapshot: return Icon_snapshot;
    case App::SelCollider: return Icon_collider;
    case App::SelLight: { int t = app.settings.lights[app.selIndex].type; return lightIcon(t); }
    case App::SelStudioLight: return Icon_sun;
    case App::SelCamera: return Icon_camera;
    case App::SelGroup: return Icon_folder;
    default: return -1;
    }
}
static bool sceneIcons(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool allowClick) {
    if (!g_iconTex || !app.showIcons) return false;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    Mat4 vp = cam.proj * cam.view;
    auto toScreen = [&](const Vec3& p, ImVec2& out) {
        float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
        float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
        float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
        if (w <= 1e-6f) return false;
        out = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
        return out.x > origin.x - 50 && out.y > origin.y - 50 && out.x < origin.x + app.viewportW + 50 && out.y < origin.y + app.viewportH + 50;
    };
    struct Item { Vec3 p; int icon; App::SelKind kind; int index; float alpha; };
    std::vector<Item> items;
    for (int i = 0; i < app.settings.lightCount; i++) {
        const ExtraLight& l = app.settings.lights[i];
        Vec3 p = l.type == LightDirectional ? sunHandlePos(app, yawPitchDir(l.yaw, l.pitch)) : Vec3(l.pos[0], l.pos[1], l.pos[2]);
        items.push_back({ p, lightIcon(l.type), App::SelLight, i, l.enabled ? 0.95f : 0.4f });
    }
    {   // the studio key / fill / rim lights, quieter
        const LightSettings* ls[3] = { &app.settings.key, &app.settings.fill, &app.settings.rim };
        for (int i = 0; i < 3; i++) {
            if (ls[i]->intensity <= 0.0f) continue;
            items.push_back({ sunHandlePos(app, yawPitchDir(ls[i]->yaw, ls[i]->pitch) * -1.0f), Icon_sun, App::SelStudioLight, i, 0.45f });
        }
    }
    for (int i = 0; i < (int)app.colliders.size(); i++)
        if (app.colliders[i].enabled && app.colliders[i].linkedMesh < 0) {
            Capsule c = colliderWorld(app, app.colliders[i]);
            items.push_back({ (c.a + c.b) * 0.5f, Icon_collider, App::SelCollider, i, 0.6f });
        }
    for (int i = 0; i < (int)app.userCameras.size(); i++) {
        const OrbitCamera& o = app.userCameras[i].orbit;
        float yaw = o.yaw * kPi / 180.0f, pitch = o.pitch * kPi / 180.0f;
        Vec3 p = o.target + Vec3(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)) * o.distance;
        items.push_back({ p, Icon_camera, App::SelCamera, i, 0.8f });
    }
    const float sz = 22.0f * dpi;
    ImGuiIO& io = ImGui::GetIO();
    int hot = -1;
    std::vector<ImVec2> sp(items.size());
    std::vector<char> on(items.size(), 0);
    for (size_t k = 0; k < items.size(); k++) {
        on[k] = toScreen(items[k].p, sp[k]);
        if (on[k] && allowClick && std::fabs(io.MousePos.x - sp[k].x) < sz * 0.6f && std::fabs(io.MousePos.y - sp[k].y) < sz * 0.6f) hot = (int)k;
    }
    for (size_t k = 0; k < items.size(); k++) {
        if (!on[k]) continue;
        const Item& it = items[k];
        bool sel = app.selKind == it.kind && app.selIndex == it.index;
        float a = sel || (int)k == hot ? 1.0f : it.alpha;
        float r = sz * 0.5f;
        dl->AddCircleFilled(sp[k], r + 3 * dpi, IM_COL32(20, 20, 22, (int)(150 * a)));
        if (sel) dl->AddCircle(sp[k], r + 3 * dpi, IM_COL32(255, 160, 40, 255), 0, 2.0f);
        else if ((int)k == hot) dl->AddCircle(sp[k], r + 3 * dpi, IM_COL32(255, 255, 255, 200), 0, 1.5f);
        ImVec2 uv0, uv1;
        iconUV(it.icon, uv0, uv1);
        dl->AddImage((ImTextureID)(intptr_t)g_iconTex, ImVec2(sp[k].x - r, sp[k].y - r), ImVec2(sp[k].x + r, sp[k].y + r), uv0, uv1, IM_COL32(255, 255, 255, (int)(255 * a)));
    }
    // The flash: the selected thing's icon pops up where it is and fades out
    double t = ImGui::GetTime() - app.flashTime;
    if (t >= 0 && t < 1.6) {
        int icon = selectionIcon(app);
        Mat4* x = nullptr; Mat4 anchor;
        ImVec2 p;
        if (icon >= 0 && selectionMatrices(app, x, anchor) && toScreen((*x * anchor).translation(), p)) {
            float k = (float)(t / 1.6), a = 1.0f - k * k;
            float r = (26.0f + 10.0f * (float)std::min(t * 4.0, 1.0)) * dpi;
            dl->AddCircleFilled(p, r + 4 * dpi, IM_COL32(20, 20, 22, (int)(160 * a)));
            dl->AddCircle(p, r + 4 * dpi, IM_COL32(255, 160, 40, (int)(230 * a)), 0, 2.0f);
            ImVec2 uv0, uv1;
            iconUV(icon, uv0, uv1);
            dl->AddImage((ImTextureID)(intptr_t)g_iconTex, ImVec2(p.x - r * 0.75f, p.y - r * 0.75f), ImVec2(p.x + r * 0.75f, p.y + r * 0.75f), uv0, uv1, IM_COL32(255, 255, 255, (int)(255 * a)));
        }
    }
    if (hot >= 0) {
        ImGui::SetTooltip("%s", items[hot].kind == App::SelLight ? app.settings.lights[items[hot].index].name :
                                items[hot].kind == App::SelStudioLight ? (items[hot].index == 0 ? "Key light" : items[hot].index == 1 ? "Fill light" : "Rim light") :
                                items[hot].kind == App::SelCollider ? app.colliders[items[hot].index].name.c_str() :
                                app.userCameras[items[hot].index].name.c_str());
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt) {
            app.multi.clear();
            selectItem(app, items[hot].kind, items[hot].index);
            return true;
        }
    }
    return hot >= 0;
}
static bool iconButton(const char* id, int icon, bool on, const char* tip, float size = 0) {
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    if (size <= 0) size = 24 * dpi;
    const ImVec4 accent = ImGui::GetStyle().Colors[ImGuiCol_SliderGrab];
    ImGui::PushStyleColor(ImGuiCol_Button, on ? ImVec4(accent.x, accent.y, accent.z, 0.55f) : ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? ImVec4(accent.x, accent.y, accent.z, 0.8f) : ImVec4(1, 1, 1, 0.10f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(accent.x, accent.y, accent.z, 0.9f));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(3 * dpi, 3 * dpi));
    bool clicked;
    if (g_iconTex) {
        ImVec2 a, b;
        iconUV(icon, a, b);
        clicked = ImGui::ImageButton(id, (ImTextureID)(intptr_t)g_iconTex, ImVec2(size, size), a, b);
    } else clicked = ImGui::Button(id, ImVec2(size + 6 * dpi, size + 6 * dpi));
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(3);
    iconTip(tip);
    return clicked;
}
static void toolbarSeparator() {
    ImGui::SameLine();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float h = ImGui::GetFrameHeight() + 6 * ImGui::GetStyle().FontScaleDpi;
    ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x + 3, p.y + 4), ImVec2(p.x + 3, p.y + h - 4), IM_COL32(255, 255, 255, 40), 1.0f);
    ImGui::Dummy(ImVec2(8, h));
    ImGui::SameLine();
}

// ---------------------------------------------------------------------------
// Lights you add, the sky / HDRI
// ---------------------------------------------------------------------------
static void aimLight(App& app, ExtraLight& l) {
    Vec3 c = (app.boundsMin + app.boundsMax) * 0.5f;
    Vec3 d = c - Vec3(l.pos[0], l.pos[1], l.pos[2]);
    if (length(d) < 1e-5f) return;
    d = normalize(d);
    l.yaw = std::atan2(d.x, d.z) * 180.0f / kPi;
    l.pitch = std::asin(std::clamp(d.y, -1.0f, 1.0f)) * 180.0f / kPi;
}

static void addLight(App& app, int type) {
    RenderSettings& s = app.settings;
    if (s.lightCount >= kMaxExtraLights) { app.message = "You can add up to 8 lights."; return; }
    ExtraLight l;
    l.type = type;
    Vec3 c = (app.boundsMin + app.boundsMax) * 0.5f;
    float r = sceneRadius(app);
    Vec3 off = type == LightSpot ? Vec3(-r * 0.9f, r * 1.1f, r * 1.2f) : Vec3(r * 1.0f, r * 0.6f, r * 1.0f);
    Vec3 p = c + off;
    l.pos[0] = p.x; l.pos[1] = p.y; l.pos[2] = p.z;
    float dist = length(off);
    l.range = r * 8.0f;
    l.radius = type == LightDirectional ? 3.0f : type == LightArea ? r * 0.35f : r * 0.04f;
    l.intensity = type == LightDirectional ? 1.5f : 2.5f * dist * dist;
    if (type == LightSpot) l.color[2] = 0.92f;
    aimLight(app, l);
    const char* base = type == LightDirectional ? "Sun" : type == LightSpot ? "Spot" : type == LightArea ? "Area" : "Point";
    int n = 1;
    for (int i = 0; i < s.lightCount; i++) if (s.lights[i].type == type) n++;
    snprintf(l.name, sizeof(l.name), "%s %d", base, n);
    s.lights[s.lightCount++] = l;
    app.selKind = App::SelLight;
    app.selIndex = s.lightCount - 1;
    app.gizmoOp = 0;
}

static void deleteLight(App& app, int i) {
    RenderSettings& s = app.settings;
    if (i < 0 || i >= s.lightCount) return;
    for (int k = i; k + 1 < s.lightCount; k++) s.lights[k] = s.lights[k + 1];
    s.lightCount--;
    groupsItemRemoved(app, App::GroupLights, i);
    if (app.selKind == App::SelLight) { app.selKind = App::SelNone; app.selIndex = -1; }
}

static bool loadHdri(App& app, const std::string& path) {
    int w = 0, h = 0, n = 0;
    float* data = stbi_loadf(path.c_str(), &w, &h, &n, 3);
    if (!data) { app.message = "Could not read that HDRI. Use an equirectangular .hdr file (2:1, like the ones on Poly Haven)."; return false; }
    app.renderer.setEnvironment(data, w, h);
    stbi_image_free(data);
    app.envPath = path;
    app.settings.hdri = true;
    app.settings.hdriBackground = true;   // you want to see the image you just loaded
    snprintf(app.settings.hdriName, sizeof(app.settings.hdriName), "%s", stemName(path).c_str());
    return true;
}
static void hdriDialog(App& app) {
    std::string p = openFileDialog(app.hwnd, L"HDR images (*.hdr)\0*.hdr\0All files\0*.*\0");
    if (!p.empty()) loadHdri(app, p);
}

// Wire markers for added lights (drawn like the collider lines).
static void lightLines(const App& app, std::vector<Vec3>& out) {
    const RenderSettings& s = app.settings;
    float r = sceneRadius(app) * 0.05f;
    for (int i = 0; i < s.lightCount; i++) {
        const ExtraLight& l = s.lights[i];
        if (!l.enabled) continue;
        float yaw = l.yaw * kPi / 180.0f, pitch = l.pitch * kPi / 180.0f;
        Vec3 d = normalize(Vec3(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)));
        Vec3 p(l.pos[0], l.pos[1], l.pos[2]);
        if (l.type == LightDirectional) {   // an arrow coming in towards the character
            Vec3 c = (app.boundsMin + app.boundsMax) * 0.5f;
            p = c - d * sceneRadius(app) * 1.3f;
        }
        const Vec3 ax[3] = { Vec3(r, 0, 0), Vec3(0, r, 0), Vec3(0, 0, r) };
        for (const Vec3& a : ax) { out.push_back(p - a); out.push_back(p + a); }
        if (l.type == LightOmni) continue;
        float len = sceneRadius(app) * 0.4f;
        out.push_back(p); out.push_back(p + d * len);
        if (l.type == LightSpot) {
            Vec3 side = std::fabs(d.y) < 0.9f ? normalize(cross(d, Vec3(0, 1, 0))) : normalize(cross(d, Vec3(1, 0, 0)));
            Vec3 up = cross(side, d);
            float rad = len * std::tan(std::clamp(l.spotAngle, 1.0f, 170.0f) * 0.5f * kPi / 180.0f);
            Vec3 c = p + d * len;
            for (int k = 0; k < 16; k++) {
                float a0 = 2 * kPi * k / 16, a1 = 2 * kPi * (k + 1) / 16;
                out.push_back(c + (side * std::cos(a0) + up * std::sin(a0)) * rad);
                out.push_back(c + (side * std::cos(a1) + up * std::sin(a1)) * rad);
                if (k % 4 == 0) { out.push_back(p); out.push_back(c + (side * std::cos(a0) + up * std::sin(a0)) * rad); }
            }
        }
    }
    // The selected studio light: an arrow coming in towards the character
    if (app.selKind == App::SelStudioLight && app.selIndex >= 0 && app.selIndex < 3) {
        const LightSettings* ls[3] = { &s.key, &s.fill, &s.rim };
        Vec3 d = yawPitchDir(ls[app.selIndex]->yaw, ls[app.selIndex]->pitch) * -1.0f;
        Vec3 c = (app.boundsMin + app.boundsMax) * 0.5f;
        Vec3 p = c - d * sceneRadius(app) * 1.3f;
        const Vec3 ax[3] = { Vec3(r, 0, 0), Vec3(0, r, 0), Vec3(0, 0, r) };
        for (const Vec3& a : ax) { out.push_back(p - a); out.push_back(p + a); }
        out.push_back(p); out.push_back(p + d * sceneRadius(app) * 0.4f);
    }
}

// ---------------------------------------------------------------------------
// Scene files (.stager): New / Open / Save / Save As / Open Recent / Package for sharing
// A scene file stores where everything came from (the character file, imported animations,
// props, textures you added, the HDRI) plus all of Stager's own state (lights, materials,
// transforms, cameras, colliders, groups, snapshots, physics), so it reopens exactly.
// ---------------------------------------------------------------------------
static std::string toHex(const void* data, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s(n * 2, '0');
    const uint8_t* b = (const uint8_t*)data;
    for (size_t i = 0; i < n; i++) { s[i * 2] = d[b[i] >> 4]; s[i * 2 + 1] = d[b[i] & 15]; }
    return s;
}
static std::vector<uint8_t> fromHex(const std::string& s) {
    std::vector<uint8_t> out(s.size() / 2);
    auto v = [](char c) { return c >= 'a' ? c - 'a' + 10 : c >= 'A' ? c - 'A' + 10 : c - '0'; };
    for (size_t i = 0; i < out.size(); i++) out[i] = (uint8_t)(v(s[i * 2]) << 4 | v(s[i * 2 + 1]));
    return out;
}
static bool fileExists(const std::string& p) { return !p.empty() && GetFileAttributesW(toWide(p).c_str()) != INVALID_FILE_ATTRIBUTES; }
static std::string folderOf(const std::string& p) { size_t s = p.find_last_of("\\/"); return s == std::string::npos ? std::string() : p.substr(0, s + 1); }
static std::string nameOf(const std::string& p) { size_t s = p.find_last_of("\\/"); return s == std::string::npos ? p : p.substr(s + 1); }

static void addRecent(const std::string& path) {
    g_recent.erase(std::remove(g_recent.begin(), g_recent.end(), path), g_recent.end());
    g_recent.insert(g_recent.begin(), path);
    if (g_recent.size() > 8) g_recent.resize(8);
    saveSettingsFile(g_app ? savedBackground(g_app->settings.bgPreset) : 5);
}

// After meshes were added (props): GPU buffers, physics slots, undo history
static void meshesChanged(App& app) {
    app.renderer.releaseScene();
    app.renderer.uploadScene(app.scene);
    app.physics.clothMeshes.resize(app.scene.meshes.size()); app.physics.meshColliders.resize(app.scene.meshes.size(), 0);
    app.physics.markDirty();
    updateBounds(app);   // (undo history stays: older steps hide the meshes added since)
}

static void importPropDialog(App& app) {
    std::string p = openFileDialog(app.hwnd);
    if (p.empty()) return;
    std::string err;
    int n = app.scene.appendProps(p, err);
    if (n == 0) { app.message = "Could not add that prop:\n\n" + err; return; }
    meshesChanged(app);
    selectItem(app, App::SelMesh, (int)app.scene.meshes.size() - n);
    app.message.clear();
}

static void newScene(App& app) {
    clearKeys(app);
    app.renderer.releaseScene();
    app.scene.makeDefault(true);   // one clay ball
    sceneLoaded(app);
    const int bg = savedBackground(app.settings.bgPreset);
    RenderSettings fresh;
    app.settings = fresh;
    applyPreset(app, 0);   // Studio
    applyPrefs(app);       // keep your grid / joint / quality preferences
    setBackground(app.settings, bg);   // and the background you were using
    app.envPath.clear();
    app.scenePath.clear();
    app.showStartCard = false;
}

// The look / material state is stored as a binary snapshot; this changes whenever its layout does,
// so a scene from a different layout skips it instead of reading garbage.
static uint32_t stateLayout() {
    uint32_t h = 6;   // bump when visitState / visitMaterial change order
    // (Material is 384 here: it grew in 0.20, but it's saved field by field, so the old size keeps old scenes readable)
    for (size_t v : { sizeof(RenderSettings), (size_t)384, sizeof(PhysicsSettings), sizeof(ClothMeshSettings), sizeof(OrbitCamera), sizeof(Mat4) })
        h = h * 2654435761u + (uint32_t)v;
    return h;
}
static bool writeScene(App& app, const std::string& path, const std::string& packDir, std::string& error) {
    // packDir != "": copy every file used into that folder and store paths relative to the scene
    std::map<std::string, std::string> packed;
    std::set<std::string> usedNames;
    const std::string packFolder = packDir.empty() ? std::string() : nameOf(packDir.substr(0, packDir.size() - 1));
    auto ref = [&](const std::string& src) -> std::string {
        if (src.empty() || packDir.empty() || src.rfind("builtin:", 0) == 0 || src.rfind("clip:", 0) == 0 || src.rfind("mem:", 0) == 0) return src;
        auto it = packed.find(src);
        if (it != packed.end()) return it->second;
        std::string name = nameOf(src);
        size_t dot = name.find_last_of('.');
        std::string stem = dot == std::string::npos ? name : name.substr(0, dot), ext = dot == std::string::npos ? "" : name.substr(dot);
        for (int k = 2; usedNames.count(name); k++) name = stem + "_" + std::to_string(k) + ext;
        usedNames.insert(name);
        CopyFileW(toWide(src).c_str(), toWide(packDir + name).c_str(), FALSE);
        return packed[src] = packFolder + "\\" + name;
    };
    FILE* f = _wfopen(toWide(path).c_str(), L"wb");
    if (!f) { error = "Couldn't write to that file."; return false; }
    fprintf(f, "STAGER=1\nversion=%s\nlayout=%u\n", kVersion, stateLayout());
    fprintf(f, "source=%s\n", ref(app.scene.path).c_str());
    // meshes made in Stager (Quad Draw): their first OBJ, before the ops that add them
    for (const Scene::Op& op : app.scene.ops)
        if (op.type == 2 && op.path.rfind("mem:", 0) == 0) {
            auto it = Scene::memFiles().find(op.path);
            if (it != Scene::memFiles().end()) fprintf(f, "memobj=%s|%s\n", op.path.c_str(), toHex(it->second.data(), it->second.size()).c_str());
        }
    rbWriteOps(app, f, [&](const std::string& p) { return ref(p); });   // the ops, with the Rig Builder's joints where they were made
    // geometry changed in Stager (modeling, UVs): the polygons, replacing what the file loads
    for (size_t mi = 0; mi < app.scene.meshes.size(); mi++) {
        const Mesh& m = app.scene.meshes[mi];
        if (!m.edited || m.deleted) continue;
        if (m.skinned) {   // its binding (props bound in Stager; FBX skins rewrite the same)
            std::vector<uint8_t> sb;
            uint32_t nb = (uint32_t)m.boneNodes.size();
            sb.insert(sb.end(), (uint8_t*)&nb, (uint8_t*)&nb + 4);
            sb.insert(sb.end(), (const uint8_t*)m.boneNodes.data(), (const uint8_t*)m.boneNodes.data() + nb * sizeof(int));
            sb.insert(sb.end(), (const uint8_t*)m.geometryToBone.data(), (const uint8_t*)m.geometryToBone.data() + nb * sizeof(Mat4));
            fprintf(f, "skin=%zu|%s\n", mi, toHex(sb.data(), sb.size()).c_str());
        }
        mdl::EditMesh em = mdl::fromMesh(m);
        std::vector<uint8_t> b;
        auto put = [&](const void* p, size_t n) { const uint8_t* q = (const uint8_t*)p; b.insert(b.end(), q, q + n); };
        uint32_t n = (uint32_t)em.P.size(); put(&n, 4); put(em.P.data(), n * sizeof(Vec3));
        n = (uint32_t)em.tmpl.size(); put(&n, 4); if (m.skinned) put(em.tmpl.data(), n * sizeof(Vertex)); else { n = 0; std::memcpy(&b[b.size() - 4], &n, 4); }
        n = (uint32_t)em.F.size(); put(&n, 4);
        for (const mdl::Face& fc : em.F) {
            put(&fc.mat, 4); uint32_t c = (uint32_t)fc.c.size(); put(&c, 4);
            for (const mdl::Corner& k : fc.c) { put(&k.p, 4); put(k.uv, 8); }
        }
        float ha = modelHardAngle((int)mi); put(&ha, 4);
        fprintf(f, "meshgeo=%zu|%s\n", mi, toHex(b.data(), b.size()).c_str());
    }
    if (app.settings.hdri && !app.envPath.empty()) fprintf(f, "hdri=%s\n", ref(app.envPath).c_str());
    fprintf(f, "clip=%d\ntime=%.6f\nfps=%g\nrange=%d|%d\n", app.scene.currentClip, app.time, app.scene.fpsOverride, app.playStart, app.playEnd);
    // Colour sets made in Stager (auto / painted cloth weights)
    for (size_t mi = 0; mi < app.scene.meshes.size(); mi++) {
        const Mesh& m = app.scene.meshes[mi];
        bool own = false;
        for (const std::string& n : m.colorSetNames) if (n.rfind("cloth (", 0) == 0 || n.rfind("smear (", 0) == 0) own = true;
        if (mi < app.physics.clothMeshes.size() && app.physics.clothMeshes[mi].enabled && !m.colorSetNames.empty()) own = true;   // may be painted here
        if (!own) continue;
        const std::vector<float>& c = m.baseColors.empty() ? m.colors : m.baseColors;
        fprintf(f, "colorsets=%zu", mi);
        for (const std::string& n : m.colorSetNames) fprintf(f, "|%s", n.c_str());
        fprintf(f, "\ncolors=%zu|%s\n", mi, toHex(c.data(), c.size() * sizeof(float)).c_str());
    }
    App::UndoEntry e;
    saveState(app, e);
    fprintf(f, "state=%s\n", toHex(e.blob.data(), e.blob.size()).c_str());
    for (const auto& r : e.refs) {   // snapshot poses
        std::vector<uint8_t> b;
        auto put = [&](const void* p, size_t n) { const uint8_t* q = (const uint8_t*)p; b.insert(b.end(), q, q + n); };
        uint32_t nw = r ? (uint32_t)r->world.size() : 0, nc = r ? (uint32_t)r->cloth.size() : 0;
        put(&nw, 4); if (nw) put(r->world.data(), nw * sizeof(Mat4));
        put(&nc, 4);
        for (uint32_t i = 0; i < nc; i++) { uint32_t nv = (uint32_t)r->cloth[i].size(); put(&nv, 4); if (nv) put(r->cloth[i].data(), nv * sizeof(Vertex)); }
        fprintf(f, "snap=%s\n", toHex(b.data(), b.size()).c_str());
    }
    bool ok = ferror(f) == 0;
    fclose(f);
    if (!ok) error = "Writing the scene failed (disk full?).";
    return ok;
}

static bool writeStage(App& app, const std::string& path, std::string& error);
static bool isStagePath(const std::string& p) { return p.size() > 6 && (p.substr(p.size() - 6) == ".stage" || p.substr(p.size() - 6) == ".STAGE"); }
// Save as: a .stage holds the scene and every file it uses, so it can be sent as is
static void saveSceneAs(App& app) {
    std::string base = app.scenePath.empty() ? stemName(app.scene.displayName) : stemName(nameOf(app.scenePath));
    std::string p = saveFileDialog(app.hwnd, L"Stager stage (*.stage)\0*.stage\0", L"stage", base + ".stage");
    if (p.empty()) return;
    std::string err;
    if (!writeStage(app, p, err)) { app.message = "Could not save the stage:\n\n" + err; return; }
    app.cleanPending = true; app.geoDirty = false;
    app.scenePath = p;
    addRecent(p);
    showToast(app, "Saved " + nameOf(p));
}
static void saveScene(App& app) {
    if (app.scenePath.empty() || !isStagePath(app.scenePath)) { saveSceneAs(app); return; }
    std::string err;
    if (!writeStage(app, app.scenePath, err)) app.message = "Could not save the stage:\n\n" + err;
    else { app.cleanPending = true; app.geoDirty = false; showToast(app, "Saved " + nameOf(app.scenePath)); }
}

// ---- "Save changes?" before closing / New / Open
static void markClean(App& app) {
    App::UndoEntry e; saveState(app, e);
    app.savedBlob = std::move(e.blob);
    app.cleanPending = false;
}
static bool docDirty(App& app) {
    if (app.cleanPending) return false;   // just loaded / saved this frame
    if (app.geoDirty) return true;
    App::UndoEntry e; saveState(app, e);
    return e.blob != app.savedBlob;
}
static std::function<void()> g_afterSave;
static bool g_askSave = false;
// Runs fn now, or after asking Save / Don't save / Cancel when there are unsaved changes
static void guardUnsaved(App& app, std::function<void()> fn) {
    if (!docDirty(app)) { fn(); return; }
    g_afterSave = std::move(fn);
    g_askSave = true;
}
static void unsavedPrompt(App& app) {
    if (g_askSave && !ImGui::IsPopupOpen("Save changes?")) ImGui::OpenPopup("Save changes?");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Save changes?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        std::string name = app.scenePath.empty() ? (app.scene.displayName.empty() ? std::string("this stage") : app.scene.displayName) : nameOf(app.scenePath);
        ImGui::Text("Save the changes to %s first?", name.c_str());
        ImGui::TextDisabled("Without saving, what you changed since it was last saved is lost.");
        ImGui::Spacing();
        const float w = ImGui::GetFontSize() * 7;
        if (ImGui::Button("Save", ImVec2(w, 0))) {
            saveScene(app);   // (a new stage asks where)
            ImGui::CloseCurrentPopup(); g_askSave = false;
            if (app.cleanPending) { auto fn = std::move(g_afterSave); g_afterSave = nullptr; if (fn) fn(); }   // saved: carry on
            else g_afterSave = nullptr;   // cancelled the Save As / failed: stay
        }
        ImGui::SameLine();
        if (ImGui::Button("Don't save", ImVec2(w, 0))) { ImGui::CloseCurrentPopup(); g_askSave = false; auto fn = std::move(g_afterSave); g_afterSave = nullptr; if (fn) fn(); }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(w, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { ImGui::CloseCurrentPopup(); g_askSave = false; g_afterSave = nullptr; }
        ImGui::EndPopup();
    }
}

static bool openScene(App& app, const std::string& path) {
    FILE* f = _wfopen(toWide(path).c_str(), L"rb");
    if (!f) { app.message = "Could not open:\n" + path; return false; }
    std::vector<std::pair<std::string, std::string>> kv;
    {
        std::string line;
        int c;
        while (true) {
            c = fgetc(f);
            if (c == EOF || c == '\n') {
                while (!line.empty() && line.back() == '\r') line.pop_back();
                size_t eq = line.find('=');
                if (eq != std::string::npos) kv.push_back({ line.substr(0, eq), line.substr(eq + 1) });
                line.clear();
                if (c == EOF) break;
            } else line += (char)c;
        }
    }
    fclose(f);
    if (kv.empty() || kv[0].first != "STAGER") { app.message = "That isn't a Stager scene file."; return false; }
    const std::string dir = folderOf(path);
    std::vector<std::string> missing;
    auto resolve = [&](const std::string& p) -> std::string {
        if (p.empty() || p.rfind("builtin:", 0) == 0 || p.rfind("clip:", 0) == 0 || p.rfind("mem:", 0) == 0) return p;   // generated / a clip name / made in Stager
        bool absolute = p.size() > 1 && (p[1] == ':' || (p[0] == '\\' && p[1] == '\\'));
        if (!absolute && fileExists(dir + p)) return dir + p;
        if (fileExists(p)) return p;
        // Moved? Look next to the scene file and in its _files folder.
        std::string n = nameOf(p);
        std::string stem = nameOf(path); stem = stem.substr(0, stem.find_last_of('.'));
        for (const std::string& c : { dir + n, dir + stem + "_files\\" + n })
            if (fileExists(c)) return c;
        missing.push_back(p);
        return std::string();
    };
    std::string source;
    for (auto& [k, v] : kv) if (k == "source") source = v;
    std::string src = resolve(source);
    app.renderer.releaseScene();
    std::string err;
    if (!source.empty() && !src.empty()) {
        if (!app.scene.loadFile(src, err)) { app.message = "Could not load the scene's character:\n" + src + "\n\n" + err; app.scene.makeEmpty(); }
    } else app.scene.makeEmpty();
    sceneLoaded(app);
    app.showStartCard = false;
    // Replay what was added on top (meshes made in Stager first: their OBJ text)
    for (auto& [k, v] : kv)
        if (k == "memobj") {
            size_t bar = v.find('|');
            if (bar == std::string::npos) continue;
            std::vector<uint8_t> b = fromHex(v.substr(bar + 1));
            Scene::memFiles()[v.substr(0, bar)] = std::string(b.begin(), b.end());
        }
    bool props = false;
    g_rbResetAdded();
    for (auto& [k, v] : kv) {
        if (k == "rigjoint") { rbReadJoint(app, v); continue; }   // a joint the Rig Builder made (in order with the ops)
        if (k != "op") continue;
        size_t a = v.find('|'), b = v.find('|', a + 1);
        if (a == std::string::npos || b == std::string::npos) continue;
        int type = std::atoi(v.substr(0, a).c_str());
        const int mid = std::atoi(v.substr(a + 1, b - a - 1).c_str());
        bool srgb = mid == 1;
        std::string p = resolve(v.substr(b + 1));
        if (p.empty()) {   // keep indices lined up: a placeholder texture / skip
            if (type == 0) { TextureData t; t.name = "missing"; t.width = t.height = 1; t.rgba = { 255, 0, 255, 255 }; app.scene.textures.push_back(t); }
            continue;
        }
        int m = 0, t = 0;
        if (type == 0) app.scene.addTextureFromFile(p, srgb, err);
        else if (type == 1) app.scene.importAnimation(p, err, m, t);
        else if (type == 2) { app.scene.appendProps(p, err); props = true; }
        else if (type == 3) app.scene.appendCharacter(p, err);
        else if (type == 4) app.scene.importAnimationFor(mid, p, err, m, t);
        else if (type == 5 && p.rfind("clip:", 0) == 0) {   // a clip you deleted
            Scene& target = (mid > 0 && mid <= (int)app.scene.extras.size() && app.scene.extras[mid - 1].scene) ? *app.scene.extras[mid - 1].scene : app.scene;
            for (int c = 0; c < (int)target.clips.size(); c++) if (target.clips[c].name == p.substr(5)) { target.removeClip(c); break; }
        }
    }
    meshesChanged(app);
    (void)props;
    int clip = -1; double time = 0;
    std::vector<uint8_t> state;
    uint32_t layout = 0;
    std::vector<std::shared_ptr<const App::SnapData>> refs;
    for (auto& [k, v] : kv) {
        if (k == "hdri") { std::string p = resolve(v); if (!p.empty()) loadHdri(app, p); }
        else if (k == "clip") clip = std::atoi(v.c_str());
        else if (k == "time") time = std::atof(v.c_str());
        else if (k == "fps") app.scene.fpsOverride = std::atof(v.c_str());
        else if (k == "range") { size_t b = v.find('|'); if (b != std::string::npos) { app.playStart = std::atoi(v.substr(0, b).c_str()); app.playEnd = std::atoi(v.substr(b + 1).c_str()); } }
        else if (k == "skin") {   // a binding made / changed in Stager
            size_t bar = v.find('|');
            int mi = std::atoi(v.substr(0, bar).c_str());
            if (mi < 0 || mi >= (int)app.scene.meshes.size() || bar == std::string::npos) continue;
            std::vector<uint8_t> b = fromHex(v.substr(bar + 1));
            uint32_t nb = 0;
            if (b.size() < 4) continue;
            std::memcpy(&nb, b.data(), 4);
            if (b.size() != 4 + nb * (sizeof(int) + sizeof(Mat4))) continue;
            Mesh& m = app.scene.meshes[mi];
            m.boneNodes.resize(nb); m.geometryToBone.resize(nb);
            std::memcpy(m.boneNodes.data(), b.data() + 4, nb * sizeof(int));
            std::memcpy(m.geometryToBone.data(), b.data() + 4 + nb * sizeof(int), nb * sizeof(Mat4));
            bool ok = true;
            for (int n : m.boneNodes) ok &= n >= 0 && n < (int)app.scene.nodeNames.size();
            if (!ok) { m.boneNodes.clear(); m.geometryToBone.clear(); continue; }
            m.skinned = true; m.instanceNodes.clear(); m.geometryToNode.clear(); m.boneBoxMin.clear(); m.boneBoxMax.clear();
        } else if (k == "meshgeo") {   // polygons edited in Stager
            size_t bar = v.find('|');
            int mi = std::atoi(v.substr(0, bar).c_str());
            if (mi < 0 || mi >= (int)app.scene.meshes.size() || bar == std::string::npos) continue;
            std::vector<uint8_t> b = fromHex(v.substr(bar + 1));
            size_t pos = 0; bool bad = false;
            auto get = [&](void* p, size_t n) { if (pos + n <= b.size()) std::memcpy(p, b.data() + pos, n); else bad = true; pos += n; };
            mdl::EditMesh em;
            uint32_t n = 0; get(&n, 4); if (n > 50000000) continue; em.P.resize(n); if (n) get(em.P.data(), n * sizeof(Vec3));
            uint32_t nt = 0; get(&nt, 4); if (nt > 50000000) continue;
            em.tmpl.resize(n);
            if (nt == n && nt) get(em.tmpl.data(), nt * sizeof(Vertex)); else for (Vertex& t : em.tmpl) { t = Vertex{}; t.weights[0] = 1; }
            uint32_t nf = 0; get(&nf, 4); if (nf > 50000000) continue;
            em.F.resize(nf);
            for (mdl::Face& fc : em.F) {
                get(&fc.mat, 4); uint32_t c = 0; get(&c, 4); if (bad || c > 1000) { bad = true; break; }
                fc.c.resize(c);
                for (mdl::Corner& k2 : fc.c) { get(&k2.p, 4); get(k2.uv, 8); if (k2.p < 0 || k2.p >= (int)n) bad = true; }
            }
            get(&em.hardAngle, 4);
            if (bad) continue;
            Mesh& m = app.scene.meshes[mi];
            m.colorSetNames.clear(); m.colors.clear();   // (the colour set lines that follow fill them back)
            mdl::toMesh(em, m);
            m.edited = true;
            m.subdivLevel = 0;
            app.renderer.uploadMesh(app.scene, mi);
        } else if (k == "colorsets") {
            std::vector<std::string> parts;
            size_t s0 = 0, s1;
            while ((s1 = v.find('|', s0)) != std::string::npos) { parts.push_back(v.substr(s0, s1 - s0)); s0 = s1 + 1; }
            parts.push_back(v.substr(s0));
            int mi = std::atoi(parts[0].c_str());
            if (mi >= 0 && mi < (int)app.scene.meshes.size()) app.scene.meshes[mi].colorSetNames.assign(parts.begin() + 1, parts.end());
        } else if (k == "colors") {
            size_t bar = v.find('|');
            int mi = std::atoi(v.substr(0, bar).c_str());
            if (mi < 0 || mi >= (int)app.scene.meshes.size() || bar == std::string::npos) continue;
            std::vector<uint8_t> b = fromHex(v.substr(bar + 1));
            Mesh& m = app.scene.meshes[mi];
            if (b.size() == m.vertices.size() * m.colorSetNames.size() * 4 * sizeof(float)) {
                m.colors.resize(b.size() / sizeof(float));
                std::memcpy(m.colors.data(), b.data(), b.size());
            }
        } else if (k == "state") state = fromHex(v);
        else if (k == "layout") layout = (uint32_t)std::strtoul(v.c_str(), nullptr, 10);
        else if (k == "snap") {
            std::vector<uint8_t> b = fromHex(v);
            auto d = std::make_shared<App::SnapData>();
            size_t pos = 0;
            auto get = [&](void* p, size_t n) { if (pos + n <= b.size()) std::memcpy(p, b.data() + pos, n); pos += n; };
            uint32_t nw = 0, nc = 0;
            get(&nw, 4); d->world.resize(nw); if (nw) get(d->world.data(), nw * sizeof(Mat4));
            get(&nc, 4); d->cloth.resize(nc);
            for (uint32_t i = 0; i < nc; i++) { uint32_t nv = 0; get(&nv, 4); d->cloth[i].resize(nv); if (nv) get(d->cloth[i].data(), nv * sizeof(Vertex)); }
            refs.push_back(d);
        }
    }
    if (clip >= 0 && clip < (int)app.scene.clips.size()) app.scene.selectClip(clip);
    bool stateSkipped = false;
    if (!state.empty() && layout != stateLayout()) { state.clear(); stateSkipped = true; }
    if (!state.empty()) {
        App::UndoEntry e;
        e.blob = std::move(state);
        e.refs = refs;
        bool hdriOn = app.settings.hdri;
        restoreState(app, e);
        if (app.envPath.empty()) app.settings.hdri = false; else app.settings.hdri = app.settings.hdri && hdriOn;
    }
    app.physics.markDirty();
    app.time = time;
    app.timeJumped = true;
    app.scenePath = path;
    addRecent(path);
    for (size_t mi = 0; mi < app.scene.meshes.size(); mi++) app.renderer.uploadSmearMask(app.scene, (int)mi);   // painted smear masks came back as colour sets
    if (!missing.empty()) {
        std::string m = "Opened, but these files are missing (moved or on another PC):\n";
        for (const std::string& x : missing) m += "\n  " + x;
        app.message = m + "\n\nPut them next to the .stager file (or use File > Package scene for sharing).";
    }
    if (stateSkipped)
        app.message += std::string(app.message.empty() ? "" : "\n\n") +
                       "This scene was saved by an older version of Stager. The character, animations, objects and textures\n"
                       "came back, but its look settings (materials, lights, positions) couldn't be read and were reset.\n"
                       "Save it again to keep it in the new format.";
    return true;
}


// ---------------------------------------------------------------------------
// Web viewer export: one .html file that shows the character in any browser (WebGL 2) - orbit,
// play / scrub the current clip, turntable, wireframe. Bone matrices are baked per frame, so it
// plays exactly what Stager plays (retargeted animation included).
// ---------------------------------------------------------------------------
static std::string base64(const uint8_t* d, size_t n) {
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    o.reserve((n + 2) / 3 * 4);
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)d[i] << 16 | (i + 1 < n ? (uint32_t)d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
        o += T[(v >> 18) & 63]; o += T[(v >> 12) & 63];
        o += i + 1 < n ? T[(v >> 6) & 63] : '=';
        o += i + 2 < n ? T[v & 63] : '=';
    }
    return o;
}
static std::string jsonStr(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
        else if (c == '<') o += "\\u003c";   // never close the <script> tag early
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
        else o += (char)c;
    }
    return o + "\"";
}
static std::string htmlEsc(const std::string& s) {
    std::string o;
    for (char c : s) { if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '&') o += "&amp;"; else if (c == '"') o += "&quot;"; else o += c; }
    return o;
}
// A texture as a data: URI (JPEG for colour without alpha, PNG otherwise), at most 2048 px.
static std::string textureDataUri(const TextureData& t, bool lossless) {
    int w = t.width, h = t.height;
    std::vector<uint8_t> px(t.rgba);
    while (w > 2048 || h > 2048) {   // halve
        int nw = std::max(1, w / 2), nh = std::max(1, h / 2);
        std::vector<uint8_t> o((size_t)nw * nh * 4);
        for (int y = 0; y < nh; y++) for (int x = 0; x < nw; x++) for (int c = 0; c < 4; c++) {
            int sum = 0;
            for (int dy = 0; dy < 2; dy++) for (int dx = 0; dx < 2; dx++)
                sum += px[((size_t)std::min(h - 1, y * 2 + dy) * w + std::min(w - 1, x * 2 + dx)) * 4 + c];
            o[((size_t)y * nw + x) * 4 + c] = (uint8_t)(sum / 4);
        }
        px.swap(o); w = nw; h = nh;
    }
    std::vector<uint8_t> out;
    auto sink = [](void* ctx, void* data, int size) { auto* v = (std::vector<uint8_t>*)ctx; v->insert(v->end(), (uint8_t*)data, (uint8_t*)data + size); };
    bool jpg = !lossless && !t.hasAlpha;
    if (jpg) stbi_write_jpg_to_func(sink, &out, w, h, 4, px.data(), 90);
    else stbi_write_png_to_func(sink, &out, w, h, 4, px.data(), w * 4);
    return std::string(jpg ? "data:image/jpeg;base64," : "data:image/png;base64,") + base64(out.data(), out.size());
}

static bool exportWebViewer(App& app, const std::string& path, std::string& error) {
    Scene& sc = app.scene;
    const RenderSettings& s = app.settings;
    // Frames: the playing clip (up to 900 frames), or the current pose
    bool anim = sc.currentClip >= 0 || (sc.sequenceOn && !sc.sequence.empty());
    for (const Scene::ExtraChar& e : sc.extras) if (!e.removed && e.scene && e.scene->currentClip >= 0) anim = true;
    const double fps = sc.fps > 0 ? sc.fps : 30.0;
    const int first = anim ? frameOf(app, sc.timeBegin()) : 0;
    const int last = anim ? std::max(first, frameOf(app, sc.timeEnd())) : 0;
    const int F = std::min(900, last - first + 1);
    std::vector<std::vector<Mat4>> poses(F);
    for (int f = 0; f < F; f++) {
        if (anim || !sc.extras.empty()) {
            sc.evaluate((first + f) / fps, poses[f]);
            for (size_t i = 0; i < poses[f].size() && (int)i < sc.mainNodeCount(); i++) poses[f][i] = app.modelXform * poses[f][i];
        }
        else poses[f] = app.nodeWorld;
    }
    std::vector<uint8_t> bin;
    auto put = [&](const void* d, size_t n) { size_t o = bin.size(); bin.insert(bin.end(), (const uint8_t*)d, (const uint8_t*)d + n); while (bin.size() % 4) bin.push_back(0); return o; };
    // textures actually used
    std::map<int, int> texMap;
    std::vector<std::string> texUris;
    auto useTex = [&](int t, bool lossless) {
        if (t < 0 || t >= (int)sc.textures.size() || sc.textures[t].rgba.empty()) return -1;
        auto it = texMap.find(t);
        if (it != texMap.end()) return it->second;
        int id = (int)texUris.size();
        texUris.push_back(textureDataUri(sc.textures[t], lossless));
        texMap[t] = id;
        return id;
    };
    std::string mats = "[";
    for (size_t i = 0; i < sc.materials.size(); i++) {
        const Material& m = sc.materials[i];
        int tex = m.useTexture ? useTex(m.texture, false) : -1;
        // every other slot, the same ones Stager's shader reads (data maps stay lossless)
        int slot[6] = { -1, -1, -1, -1, -1, -1 };   // normal, ORM, roughness, metallic, AO, emissive, opacity below
        const int ids[6] = { TexNormal, TexORM, TexRoughness, TexMetallic, TexAO, TexEmissive };
        if (m.useTexture) for (int k = 0; k < 6; k++) slot[k] = useTex(m.tex[ids[k]], k != 5);
        int opac = (m.useTexture && m.alphaCutout) ? useTex(m.tex[TexOpacity], true) : -1;
        const bool cut = m.alphaCutout || m.shading == 2;
        char b[1600];
        snprintf(b, sizeof(b), "%s{\"name\":%s,\"color\":[%g,%g,%g,%g],\"rough\":%g,\"metal\":%g,\"spec\":%g,\"normalStrength\":%g,\"cutout\":%s,\"alphaThreshold\":%g,"
                 "\"emissive\":[%g,%g,%g],\"emissiveStrength\":%g,\"sheen\":%g,\"sheenColor\":[%g,%g,%g],\"coat\":%g,\"doubleSided\":%s,\"tex\":%d,\"nrm\":%d,"
                 "\"orm\":%d,\"roughTex\":%d,\"metalTex\":%d,\"aoTex\":%d,\"emisTex\":%d,\"opacTex\":%d,\"flipY\":%s,\"aoStrength\":%g,\"opacity\":%g}",
                 i ? "," : "", jsonStr(m.name).c_str(), m.baseColor[0], m.baseColor[1], m.baseColor[2], m.baseColor[3], m.roughness, m.metallic, m.specular, m.normalStrength,
                 cut ? "true" : "false", m.alphaThreshold, m.emissive[0], m.emissive[1], m.emissive[2], m.emissiveStrength,
                 m.sheen, m.sheenColor[0], m.sheenColor[1], m.sheenColor[2], m.coat, (m.doubleSided || m.shading != 0) ? "true" : "false", tex, slot[0],
                 slot[1], slot[2], slot[3], slot[4], slot[5], opac, m.normalFlipY ? "true" : "false", m.aoStrength, std::clamp(m.opacity, 0.0f, 1.0f));
        mats += b;
    }
    mats += "]";
    std::string meshes = "[";
    int meshCount = 0;
    size_t totalVerts = 0;
    for (size_t mi = 0; mi < sc.meshes.size(); mi++) {
        const Mesh& m = sc.meshes[mi];
        if (m.deleted || !m.visible || m.vertices.empty() || m.indices.empty()) continue;
        const size_t n = m.vertices.size();
        const int copies = m.skinned ? 1 : std::max<int>(1, (int)m.instanceNodes.size());
        for (int inst = 0; inst < copies; inst++) {
            std::vector<float> pos(n * 3), nrm(n * 3), uv(n * 2), wts(n * 4), tan(n * 4);
            std::vector<uint16_t> bones(n * 4);
            for (size_t v = 0; v < n; v++) {
                const Vertex& x = m.vertices[v];
                for (int k = 0; k < 3; k++) { pos[v * 3 + k] = x.pos[k]; nrm[v * 3 + k] = x.nrm[k]; }
                uv[v * 2] = x.uv[0]; uv[v * 2 + 1] = x.uv[1];
                for (int k = 0; k < 4; k++) {
                    tan[v * 4 + k] = x.tan[k];
                    bones[v * 4 + k] = m.skinned ? x.bones[k] : 0;
                    wts[v * 4 + k] = m.skinned ? x.weights[k] : (k == 0 ? 1.0f : 0.0f);
                }
            }
            const int nb = m.skinned ? (int)m.boneNodes.size() : 1;
            std::vector<float> pal((size_t)F * nb * 12);
            for (int f = 0; f < F; f++)
                for (int b = 0; b < nb; b++) {
                    Mat4 mm = m.skinned ? m.userXform * poses[f][m.boneNodes[b]] * m.geometryToBone[b]
                                        : (m.attachKeys.empty() ? m.userXform : attachXform(m, poses[f], (double)(first + f))) *
                                              (m.instanceNodes.empty() ? Mat4::identity() : instanceWorld(poses[f], m, inst));
                    float* d = &pal[((size_t)f * nb + b) * 12];
                    for (int r = 0; r < 3; r++) for (int c = 0; c < 4; c++) d[r * 4 + c] = mm.m[r][c];
                }
            size_t oPos = put(pos.data(), pos.size() * 4), oN = put(nrm.data(), nrm.size() * 4), oUv = put(uv.data(), uv.size() * 4);
            size_t oB = put(bones.data(), bones.size() * 2), oW = put(wts.data(), wts.size() * 4), oT = put(tan.data(), tan.size() * 4);
            size_t oI = put(m.indices.data(), m.indices.size() * 4);
            size_t oWire = m.wireIndices.empty() ? 0 : put(m.wireIndices.data(), m.wireIndices.size() * 4);
            size_t oPal = put(pal.data(), pal.size() * 4);
            std::string parts = "[";
            for (size_t p = 0; p < m.parts.size(); p++) {
                char b[96];
                snprintf(b, sizeof(b), "%s{\"start\":%u,\"count\":%u,\"mat\":%d}", p ? "," : "", m.parts[p].indexStart, m.parts[p].indexCount, m.parts[p].material);
                parts += b;
            }
            parts += "]";
            char b[640];
            snprintf(b, sizeof(b), "%s{\"name\":%s,\"vcount\":%zu,\"pos\":%zu,\"nrm\":%zu,\"uv\":%zu,\"bones\":%zu,\"weights\":%zu,\"tan\":%zu,"
                     "\"idx\":%zu,\"icount\":%zu,\"wire\":%zu,\"wcount\":%zu,\"nbones\":%d,\"pal\":%zu,\"outline\":%s,\"parts\":",
                     meshCount ? "," : "", jsonStr(m.name).c_str(), n, oPos, oN, oUv, oB, oW, oT, oI, m.indices.size(), oWire, m.wireIndices.size(),
                     nb, oPal, m.outlineMode == 1 ? "false" : "true");
            meshes += b + parts + "}";
            meshCount++;
            totalVerts += n;
        }
    }
    meshes += "]";
    if (meshCount == 0) { error = "There's nothing visible to export."; return false; }
    // lights: direction towards the light, colour, intensity
    const RenderSettings ls = lightsForModel(app, app.settings, 0.0f);   // per-light "follow model" applied
    const float camYaw = ls.lightsFollowCamera ? app.orbit.yaw : 0.0f;
    auto lightJson = [&](const LightSettings& l) {
        Vec3 d = yawPitchDir(l.yaw + camYaw, l.pitch);
        char b[256];
        snprintf(b, sizeof(b), "{\"dir\":[%g,%g,%g],\"col\":[%g,%g,%g],\"intensity\":%g}", d.x, d.y, d.z, l.color[0], l.color[1], l.color[2],
                 (l.enabled && !l.removed) ? l.intensity : 0.0f);
        return std::string(b);
    };
    Vec3 c = (app.boundsMin + app.boundsMax) * 0.5f;
    const float radius = sceneRadius(app);
    const OrbitCamera& o = app.orbit;
    std::string bgTop, bgBot;
    {
        char b[256];
        snprintf(b, sizeof(b), "[%g,%g,%g]", s.bgTop[0], s.bgTop[1], s.bgTop[2]); bgTop = b;
        snprintf(b, sizeof(b), "[%g,%g,%g]", s.bgBottom[0], s.bgBottom[1], s.bgBottom[2]); bgBot = b;
    }
    char hdr[2048];
    snprintf(hdr, sizeof(hdr),
             "{\"version\":1,\"frames\":%d,\"fps\":%g,\"firstFrame\":%d,\"center\":[%g,%g,%g],\"radius\":%g,\"groundY\":%g,"
             "\"camera\":{\"target\":[%g,%g,%g],\"distance\":%g,\"yaw\":%g,\"pitch\":%g,\"fov\":%g},"
             "\"sky\":[%g,%g,%g],\"ground\":[%g,%g,%g],\"ambient\":%g,\"exposure\":%g,\"bgTop\":%s,\"bgBottom\":%s,\"vignette\":%g,"
             "\"shadowOpacity\":%g,\"toon\":%s,\"toonShadow\":[%g,%g,%g],\"toonSoft\":%g,\"lightsFollowCamera\":%s,"
             "\"outline\":{\"on\":%s,\"width\":%g,\"color\":[%g,%g,%g]},",
             F, fps, first, c.x, c.y, c.z, radius, sc.groundHeight,
             o.target.x, o.target.y, o.target.z, o.distance, o.yaw, o.pitch, fovFromFocal(o.focalLength),
             s.skyColor[0], s.skyColor[1], s.skyColor[2], s.groundColor[0], s.groundColor[1], s.groundColor[2], s.skyLighting ? s.ambient : 0.0f,
             s.exposure, bgTop.c_str(), bgBot.c_str(), s.vignette, s.groundShadow ? s.groundShadowOpacity : 0.0f,
             s.mode == 1 ? "true" : "false", s.toonShadowTint[0], s.toonShadowTint[1], s.toonShadowTint[2], std::max(0.01f, s.toonSoftness),
             s.lightsFollowCamera ? "true" : "false",
             (s.outline && (s.mode == 1 || s.outlineEverywhere)) ? "true" : "false", s.outlineWidth, s.outlineColor[0], s.outlineColor[1], s.outlineColor[2]);
    std::string json = std::string(hdr) + "\"lights\":{\"key\":" + lightJson(ls.key) + ",\"fill\":" + lightJson(ls.fill) + ",\"rim\":" + lightJson(ls.rim) +
                       "},\"materials\":" + mats + ",\"meshes\":" + meshes + "}";
    std::string texJson = "[";
    for (size_t i = 0; i < texUris.size(); i++) texJson += (i ? "," : "") + jsonStr(texUris[i]);
    texJson += "]";
    std::string title = app.scenePath.empty() ? (sc.displayName.empty() ? std::string("Stager scene") : sc.displayName) : stemName(nameOf(app.scenePath));
    std::string html = kWebViewerHtml;
    auto replaceAll = [&](const std::string& from, const std::string& to) {
        for (size_t p = html.find(from); p != std::string::npos; p = html.find(from, p + to.size())) html.replace(p, from.size(), to);
    };
    replaceAll("__TITLE__", htmlEsc(title));
    replaceAll("__SCENE_JSON__", json);
    replaceAll("__TEXTURES__", texJson);
    replaceAll("__SCENE_BIN__", base64(bin.data(), bin.size()));
    FILE* f = _wfopen(toWide(path).c_str(), L"wb");
    if (!f) { error = "Couldn't write to that file."; return false; }
    fwrite(html.data(), 1, html.size(), f);
    bool ok = ferror(f) == 0;
    fclose(f);
    if (!ok) error = "Writing failed (disk full?).";
    (void)totalVerts;
    return ok;
}

static void exportWebViewerDialog(App& app) {
    std::string base = app.scenePath.empty() ? stemName(app.scene.displayName) : stemName(nameOf(app.scenePath));
    std::string p = saveFileDialog(app.hwnd, L"Web page (*.html)\0*.html\0", L"html", base + ".html");
    if (p.empty()) return;
    std::string err;
    if (!exportWebViewer(app, p, err)) { app.message = "Could not export the web viewer:\n\n" + err; return; }
    long long bytes = 0;
    { FILE* f = _wfopen(toWide(p).c_str(), L"rb"); if (f) { fseek(f, 0, SEEK_END); bytes = ftell(f); fclose(f); } }
    app.message = "Exported the web viewer (" + std::to_string(bytes / (1024 * 1024)) + " MB):\n" + p +
                  "\n\nOpen it in any browser - drag to orbit, play / scrub the animation, turntable.\n"
                  "Put it on your portfolio site or send the file. Real-time look: lights, materials, toon and outlines;\n"
                  "ray tracing, look filters and cloth simulation stay in Stager.";
    ShellExecuteW(nullptr, L"open", toWide(p).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// Importing into a scene that already has something: ask whether to add it or replace
static std::string g_importAsk;
static void addToScene(App& app, const std::string& p) {
    std::string err;
    int n = app.scene.appendProps(p, err);
    if (n == 0) { app.message = "Could not add that file:\n\n" + err; return; }
    meshesChanged(app);
    selectItem(app, App::SelMesh, (int)app.scene.meshes.size() - n);
    addRecent(p);
}
// Add > Shape / Prop: a generated object, set down on the floor beside the character
static void addBuiltin(App& app, const char* id) {
    std::string err;
    const int before = (int)app.scene.meshes.size();
    bool hadSomething = false;
    for (const Mesh& m : app.scene.meshes) if (!m.deleted && m.visible) hadSomething = true;
    updateBounds(app);
    const Vec3 bmin = app.boundsMin, bmax = app.boundsMax;
    int n = app.scene.appendProps(std::string("builtin:") + id, err);
    if (n == 0) { app.message = "Could not add that:\n\n" + err; return; }
    Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
    for (int i = before; i < (int)app.scene.meshes.size(); i++) {
        const Mesh& m = app.scene.meshes[i];
        for (size_t k = 0; k < m.geometryToNode.size(); k++)
            for (const Vertex& v : m.vertices) { Vec3 q = m.geometryToNode[k].transformPoint(Vec3(v.pos[0], v.pos[1], v.pos[2])); mn = vmin(mn, q); mx = vmax(mx, q); }
    }
    const bool plane = std::string(id) == "plane";
    Vec3 to(0, app.scene.groundHeight - mn.y, 0);
    if (hadSomething && !plane) to.x = bmax.x + 0.15f - mn.x, to.z = (bmin.z + bmax.z) * 0.5f - (mn.z + mx.z) * 0.5f;
    if (plane) to.y += 0.001f;   // just above the floor grid
    if (std::string(id) == "backdrop" && hadSomething) to = Vec3((bmin.x + bmax.x) * 0.5f, app.scene.groundHeight, (bmin.z + bmax.z) * 0.5f);   // around the character
    for (int i = before; i < (int)app.scene.meshes.size(); i++) app.scene.meshes[i].userXform = translation(to);
    meshesChanged(app);
    selectItem(app, App::SelMesh, before);
}
// ---- Studio background: a seamless paper backdrop mesh (and a mirror ball) around the character.
// They're set dressing (Mesh::stage): left out of bounds / framing / the shadow fit; the backdrop is locked.
static int addStudioPiece(App& app, const char* id) {
    std::string err;
    updateBounds(app);
    const Vec3 bmin = app.boundsMin, bmax = app.boundsMax;
    const int before = (int)app.scene.meshes.size();
    if (app.scene.appendProps(std::string("builtin:") + id, err) == 0) return -1;
    const float h = std::max(0.2f, bmax.y - bmin.y);
    const float k = std::max(1.0f, h / 1.8f);   // sized for a 1.8 m character; bigger ones get a bigger set
    const Vec3 c = (bmin + bmax) * 0.5f;
    const bool ball = std::string(id) != "backdrop";
    for (int i = before; i < (int)app.scene.meshes.size(); i++) {
        Mat4 sc = Mat4::identity();
        if (!ball) { sc.m[0][0] = sc.m[1][1] = sc.m[2][2] = k; }
        Vec3 at = ball ? Vec3(bmax.x + 0.35f * k, app.scene.groundHeight, c.z + 0.25f * k) : Vec3(c.x, app.scene.groundHeight, c.z);
        app.scene.meshes[i].userXform = translation(at) * sc;
    }
    return before;
}
static bool hasStage(const App& app, int kind, bool liveOnly) {
    for (const Mesh& m : app.scene.meshes) if (m.stage == kind && (!liveOnly || !m.deleted)) return true;
    return false;
}
static void setMirrorBall(App& app, bool on) {
    bool any = false;
    for (Mesh& m : app.scene.meshes) if (m.stage == 2 && !m.deleted) { m.visible = on; any = true; }
    if (on && !any && addStudioPiece(app, "mirrorball") >= 0) meshesChanged(app);
}
static bool mirrorBallShown(const App& app) {
    for (const Mesh& m : app.scene.meshes) if (m.stage == 2 && !m.deleted && m.visible) return true;
    return false;
}
// Every frame: Studio on = the backdrop is there (added the first time); leaving Studio hides the set.
static void syncStudio(App& app) {
    static int last = -1;
    const int bg = app.settings.bgPreset;
    const bool want = bg == 5 && !(app.settings.hdri && app.settings.hdriBackground);
    const bool was = last == 5;
    if (want && !hasStage(app, 1, false)) {   // first time (or a new scene): build the set
        bool added = addStudioPiece(app, "backdrop") >= 0;
        if (!hasStage(app, 2, false)) added |= addStudioPiece(app, "mirrorball") >= 0;
        if (added) meshesChanged(app);
    } else if (want && !was && last != -1) {   // back to Studio: show it again
        for (Mesh& m : app.scene.meshes) if (m.stage) { m.deleted = false; m.visible = true; }
        meshesChanged(app);
    } else if (!want && was) {
        for (Mesh& m : app.scene.meshes) if (m.stage && !m.deleted && m.visible) m.visible = false;
    }
    last = want ? 5 : bg;
}
// Import > Add as a character: another skinned, animated character beside the first one
static void addCharacter(App& app, const std::string& p) {
    std::string err;
    updateBounds(app);
    const Vec3 bmin = app.boundsMin, bmax = app.boundsMax;
    bool hadSomething = false;
    for (const Mesh& m : app.scene.meshes) if (!m.deleted && m.visible) hadSomething = true;
    if (!app.scene.appendCharacter(p, err)) { app.message = "Could not add that character:\n\n" + err; return; }
    const int k = (int)app.scene.extras.size() - 1;
    Scene::ExtraChar& e = app.scene.extras[k];
    // stand it next to what's there, on the same floor
    std::vector<Mat4> w;
    e.scene->evaluate(e.scene->timeBegin(), w);
    Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
    for (const Mat4& m : w) { mn = vmin(mn, m.translation()); mx = vmax(mx, m.translation()); }
    if (hadSomething && !w.empty()) {
        float gap = std::max(0.3f, (bmax.x - bmin.x) * 0.25f);
        e.xform = translation(Vec3(bmax.x + gap - mn.x, 0, 0));
    }
    meshesChanged(app);
    app.timeJumped = true;
    if (e.scene->currentClip >= 0) app.playing = true;
    app.playStart = app.playEnd = -1;   // the range grows to fit its clip
    selectItem(app, App::SelExtra, k);
    addRecent(p);
}
static void importAnimationForDialog(App& app, int k) {
    std::string p = openFileDialog(app.hwnd);
    if (p.empty()) return;
    std::string err; int m = 0, t = 0;
    if (app.scene.importAnimationFor(k, p, err, m, t) == 0) { app.message = "Could not import that animation:\n\n" + err; return; }
    app.timeJumped = true;
    app.message = "Added the animation to " + app.scene.extras[k].name + "  (" + std::to_string(m) + " of " + std::to_string(t) + " joints matched).";
}
static void importFile(App& app, const std::string& p) {
    bool empty = true;
    for (const Mesh& m : app.scene.meshes) if (!m.deleted) empty = false;
    if (empty) { loadFile(app, p); app.scenePath.clear(); addRecent(p); return; }
    g_importAsk = p;
}
static void importDialog(App& app) { std::string p = openFileDialog(app.hwnd); if (!p.empty()) importFile(app, p); }
static void importAskPopup(App& app) {
    if (!g_importAsk.empty() && !ImGui::IsPopupOpen("Import###importask")) ImGui::OpenPopup("Import###importask");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Import###importask", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%s", nameOf(g_importAsk).c_str());
        ImGui::TextDisabled("There's already something in the scene.");
        ImGui::Spacing();
        if (ImGui::Button("Add as a character", ImVec2(ImGui::GetFontSize() * 11, 0))) { std::string p = g_importAsk; g_importAsk.clear(); ImGui::CloseCurrentPopup(); addCharacter(app, p); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Keeps everything and adds this file as another character: skeleton, skin and its animation,\nwith its own place in the Outliner. Move it with the gizmo.");
        ImGui::SameLine();
        if (ImGui::Button("Add as an object", ImVec2(ImGui::GetFontSize() * 11, 0))) { std::string p = g_importAsk; g_importAsk.clear(); ImGui::CloseCurrentPopup(); addToScene(app, p); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Keeps everything and adds this file's meshes as objects (props) you can move.\nA skinned file comes in frozen in its first pose.");
        ImGui::SameLine();
        if (ImGui::Button("Replace the character", ImVec2(ImGui::GetFontSize() * 11, 0))) { std::string p = g_importAsk; g_importAsk.clear(); ImGui::CloseCurrentPopup(); loadFile(app, p); app.scenePath.clear(); addRecent(p); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Loads this file as the character (skeleton, animation), replacing the current one.");
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) { g_importAsk.clear(); ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
}

// ---------------------------------------------------------------------------
// Stages (.stage): one file with the scene AND every file it uses inside it - send it to anyone
// with Stager and it opens exactly the same. Inside: "STAGE1", the scene text, then the files.
// ---------------------------------------------------------------------------
static std::string tempFolder(const std::string& name) {
    wchar_t t[MAX_PATH];
    GetTempPathW(MAX_PATH, t);
    std::string d = toUtf8(t) + name + "\\";
    std::filesystem::remove_all(std::filesystem::path(toWide(d)));
    std::filesystem::create_directories(std::filesystem::path(toWide(d)));
    return d;
}
static bool writeStage(App& app, const std::string& path, std::string& error) {
    const std::string tmp = tempFolder("stager_pack_" + std::to_string(GetCurrentProcessId()));
    const std::string files = tmp + "files\\";
    std::filesystem::create_directories(std::filesystem::path(toWide(files)));
    if (!writeScene(app, tmp + "scene.stager", files, error)) return false;
    auto readAll = [](const std::string& p, std::vector<uint8_t>& out) {
        FILE* f = _wfopen(toWide(p).c_str(), L"rb");
        if (!f) return false;
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        out.resize(n > 0 ? (size_t)n : 0);
        bool ok = n <= 0 || fread(out.data(), 1, out.size(), f) == out.size();
        fclose(f);
        return ok;
    };
    std::vector<uint8_t> text;
    if (!readAll(tmp + "scene.stager", text)) { error = "Couldn't read the scene back."; return false; }
    std::string part = path + ".part";
    FILE* f = _wfopen(toWide(part).c_str(), L"wb");
    if (!f) { error = "Couldn't write to that file."; return false; }
    fwrite("STAGE1\n", 1, 7, f);
    uint64_t tl = text.size();
    fwrite(&tl, 8, 1, f); fwrite(text.data(), 1, text.size(), f);
    std::vector<std::filesystem::path> list;
    for (auto& e : std::filesystem::directory_iterator(std::filesystem::path(toWide(files)))) if (e.is_regular_file()) list.push_back(e.path());
    uint32_t n = (uint32_t)list.size();
    fwrite(&n, 4, 1, f);
    std::vector<uint8_t> data;
    for (auto& fp : list) {
        std::string name = toUtf8(fp.filename().wstring());
        uint32_t nl = (uint32_t)name.size();
        if (!readAll(toUtf8(fp.wstring()), data)) { fclose(f); error = "Couldn't read " + name; return false; }
        uint64_t sz = data.size();
        fwrite(&nl, 4, 1, f); fwrite(name.data(), 1, nl, f); fwrite(&sz, 8, 1, f); fwrite(data.data(), 1, data.size(), f);
    }
    bool ok = ferror(f) == 0;
    fclose(f);
    std::filesystem::remove_all(std::filesystem::path(toWide(tmp)));
    if (!ok) { error = "Writing the stage failed (disk full?)."; DeleteFileW(toWide(part).c_str()); return false; }
    MoveFileExW(toWide(part).c_str(), toWide(path).c_str(), MOVEFILE_REPLACE_EXISTING);
    return true;
}
// Unpacks a stage into Stager's cache folder and opens it from there
static bool openStage(App& app, const std::string& path) {
    FILE* f = _wfopen(toWide(path).c_str(), L"rb");
    if (!f) { app.message = "Could not open:\n" + path; return false; }
    char magic[7] = {};
    if (fread(magic, 1, 7, f) != 7 || std::memcmp(magic, "STAGE1\n", 7) != 0) { fclose(f); app.message = "That isn't a Stager stage file."; return false; }
    wchar_t base[MAX_PATH] = L"";
    GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    uint64_t h = 1469598103934665603ull;
    for (char c : path) h = (h ^ (uint8_t)c) * 1099511628211ull;
    std::string stem = nameOf(path); stem = stem.substr(0, stem.find_last_of('.'));
    char hb[24]; snprintf(hb, sizeof(hb), "%08llx", (unsigned long long)(h & 0xffffffffull));
    std::string dir = toUtf8(base) + "\\Stager\\stages\\" + stem + "-" + hb + "\\";
    std::filesystem::remove_all(std::filesystem::path(toWide(dir)));
    std::filesystem::create_directories(std::filesystem::path(toWide(dir + "files")));
    bool ok = true;
    uint64_t tl = 0;
    ok = fread(&tl, 8, 1, f) == 1 && tl < (1ull << 31);
    std::vector<uint8_t> buf;
    if (ok) { buf.resize(tl); ok = fread(buf.data(), 1, tl, f) == tl; }
    if (ok) { FILE* o = _wfopen(toWide(dir + "scene.stager").c_str(), L"wb"); if (o) { fwrite(buf.data(), 1, buf.size(), o); fclose(o); } else ok = false; }
    uint32_t n = 0;
    if (ok) ok = fread(&n, 4, 1, f) == 1 && n < 100000;
    for (uint32_t i = 0; ok && i < n; i++) {
        uint32_t nl = 0; uint64_t sz = 0;
        ok = fread(&nl, 4, 1, f) == 1 && nl < 4096;
        std::string name(nl, '\0');
        if (ok) ok = fread(name.data(), 1, nl, f) == nl && fread(&sz, 8, 1, f) == 1;
        if (ok && (name.find("..") != std::string::npos || name.find_first_of("\\/:") != std::string::npos)) ok = false;   // stay in our folder
        if (!ok) break;
        FILE* o = _wfopen(toWide(dir + "files\\" + name).c_str(), L"wb");
        if (!o) { ok = false; break; }
        std::vector<uint8_t> chunk(1 << 20);
        while (sz > 0 && ok) {
            size_t k = (size_t)std::min<uint64_t>(sz, chunk.size());
            ok = fread(chunk.data(), 1, k, f) == k;
            fwrite(chunk.data(), 1, k, o);
            sz -= k;
        }
        fclose(o);
    }
    fclose(f);
    if (!ok) { app.message = "That stage file is damaged or incomplete:\n" + path; return false; }
    bool opened = openScene(app, dir + "scene.stager");
    app.scenePath = path;   // saving goes back to the .stage
    g_recent.erase(std::remove(g_recent.begin(), g_recent.end(), dir + "scene.stager"), g_recent.end());
    addRecent(path);
    return opened;
}

// Windows: open .stage files with this Stager when double-clicked
// .stage files open in Stager and show its icon. Done quietly at startup (per user, no admin);
// only written when the association points somewhere else (e.g. a copy you moved).
static bool registerStageFiles(bool force) {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\" \"%1\"";
    std::wstring icon = L"\"" + std::wstring(exe) + L"\",-101";   // the app icon resource
    if (!force) {
        wchar_t cur[1024] = {}; DWORD sz = sizeof(cur);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Classes\\Stager.Stage\\DefaultIcon", nullptr, RRF_RT_REG_SZ, nullptr, cur, &sz) == ERROR_SUCCESS &&
            icon == cur) return true;
    }
    auto setKey = [](const wchar_t* key, const wchar_t* name, const std::wstring& value) {
        HKEY k;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, key, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
        bool ok = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)value.c_str(), (DWORD)((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
        RegCloseKey(k);
        return ok;
    };
    bool ok = setKey(L"Software\\Classes\\.stage", nullptr, L"Stager.Stage") &&
              setKey(L"Software\\Classes\\Stager.Stage", nullptr, L"Stager stage") &&
              setKey(L"Software\\Classes\\Stager.Stage\\DefaultIcon", nullptr, icon) &&
              setKey(L"Software\\Classes\\Stager.Stage\\shell\\open\\command", nullptr, cmd);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return ok;
}
static void associateStageFiles(App& app) {
    bool ok0 = registerStageFiles(true);
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\" \"%1\"";
    std::wstring icon = L"\"" + std::wstring(exe) + L"\",-101";
    (void)ok0;
    auto setKey = [](const wchar_t* key, const wchar_t* name, const std::wstring& value) {
        HKEY k;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, key, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
        bool ok = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)value.c_str(), (DWORD)((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
        RegCloseKey(k);
        return ok;
    };
    bool ok = setKey(L"Software\\Classes\\.stage", nullptr, L"Stager.Stage") &&
              setKey(L"Software\\Classes\\Stager.Stage", nullptr, L"Stager stage") &&
              setKey(L"Software\\Classes\\Stager.Stage\\DefaultIcon", nullptr, icon) &&
              setKey(L"Software\\Classes\\Stager.Stage\\shell\\open\\command", nullptr, cmd);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    app.message = ok ? "Done: double-clicking a .stage file now opens it in this copy of Stager." : "Windows didn't allow changing the file association.";
}
// File > Open: a .stager scene, or an FBX / OBJ character
// ============================================================================
// Scene setup: what each object is (character, prop, set, cloth, VFX), lights and cameras from the file
// ============================================================================
const char* kRoleNames[] = { "Character", "Prop", "Set / environment", "Cloth", "VFX" };
static void roleFlags(Mesh& m) {   // what the type means for framing / shadows / the Outliner
    if (m.stage == 1 || m.stage == 2) return;   // the studio set keeps its own
    m.prop = m.role == 1 || m.role == 2 || m.role == 4;
    m.stage = m.role == 2 ? 3 : m.role == 4 ? 4 : 0;
}
static void setMeshRole(App& app, int mi, int role) {
    if (mi < 0 || mi >= (int)app.scene.meshes.size()) return;
    Mesh& m = app.scene.meshes[mi];
    const int was = m.role;
    m.role = std::clamp(role, 0, 4);
    roleFlags(m);
    if (was == 3 && m.role != 3 && mi < (int)app.physics.clothMeshes.size()) { app.physics.clothMeshes[mi].enabled = false; app.physics.markDirty(); }
    if (m.role == 3 && !(mi < (int)app.physics.clothMeshes.size() && app.physics.clothMeshes[mi].enabled)) makeMeshCloth(app, mi);
    if (m.role == 4 && was != 4)   // VFX: glows in its own colour, casts no shadow, no ink line
        for (MeshPart& part : m.parts) if (part.material >= 0 && part.material < (int)app.scene.materials.size()) {
            Material& mt = app.scene.materials[part.material];
            for (int k = 0; k < 3; k++) mt.emissive[k] = mt.baseColor[k];
            mt.emissiveStrength = std::max(mt.emissiveStrength, 2.0f);
            mt.doubleSided = true;
        }
    app.timeJumped = true;
}
static int guessRole(const App& app, int mi) {
    const Mesh& m = app.scene.meshes[mi];
    std::string n = m.name; for (char& c : n) c = (char)std::tolower((unsigned char)c);
    auto has = [&](std::initializer_list<const char*> ws) { for (const char* w : ws) if (n.find(w) != std::string::npos) return true; return false; };
    if (has({ "vfx", "fx_", "_fx", "trail", "slash", "spark", "glow", "beam", "smoke", "flame", "fire", "energy", "shockwave", "aura", "muzzle" })) return 4;
    if (m.skinned) return has({ "cape", "cloak", "skirt", "scarf", "flag", "banner", "curtain" }) ? 3 : 0;
    if (has({ "cape", "cloak", "skirt", "scarf", "flag", "banner", "curtain", "cloth", "sheet", "tarp" })) return 3;
    if (has({ "floor", "ground", "wall", "env", "terrain", "building", "room", "backdrop", "background", "sky", "street", "road", "level", "set_", "_set", "stage" })) return 2;
    // big static things are the set; small ones are props
    Vec3 e = m.localMax - m.localMin;
    const float big = std::max(e.x, std::max(e.y, e.z));
    float charH = 1.8f;
    for (const Mesh& o : app.scene.meshes) if (o.skinned) { charH = std::max(0.5f, app.boundsMax.y - app.boundsMin.y); break; }
    return big > charH * 2.5f ? 2 : 1;
}
static void sceneSetupGuess(App& app) {
    int statics = 0;
    for (int i = 0; i < (int)app.scene.meshes.size(); i++) {
        Mesh& m = app.scene.meshes[i];
        if (m.stage == 1 || m.stage == 2 || m.deleted) continue;
        if (!m.skinned) statics++;
        const int r = guessRole(app, i);
        if (r == 3) { m.role = 0; continue; }   // cloth only when you say so (it starts a simulation)
        m.role = r;
        roleFlags(m);
    }
    if (statics >= 2 || !app.scene.lights.empty() || app.scene.cameras.size() > 0) app.showSceneSetup = true;
}
// Lights from the file -> Stager lights (up to 8), brightness relative to the file's brightest
static void importFileLights(App& app) {
    const Scene& sc = app.scene;
    RenderSettings& s = app.settings;
    if (sc.lights.empty()) return;
    std::vector<float> iv;
    for (const LightInfo& l : sc.lights) iv.push_back(std::max(1e-4f, l.intensity));
    std::sort(iv.begin(), iv.end());
    const float med = iv[iv.size() / 2];
    s.lightCount = 0;
    for (const LightInfo& l : sc.lights) {
        if (s.lightCount >= kMaxExtraLights) break;
        ExtraLight e;
        snprintf(e.name, sizeof(e.name), "%s", l.name.c_str());
        const Mat4 W = (l.node >= 0 && l.node < (int)app.nodeWorld.size()) ? app.nodeWorld[l.node] : Mat4::identity();
        Vec3 p = W.translation();
        e.pos[0] = p.x; e.pos[1] = p.y; e.pos[2] = p.z;
        Vec3 d = W.transformPoint(l.localDir) - p;
        if (length(d) < 1e-6f) d = Vec3(0, -1, 0);
        dirYawPitch(d, e.yaw, e.pitch);
        e.type = l.type == 1 ? LightDirectional : l.type == 2 ? LightSpot : l.type == 3 ? LightArea : LightOmni;
        for (int k = 0; k < 3; k++) e.color[k] = l.color[k];
        const float rel = l.intensity / med;
        e.intensity = std::clamp((e.type == LightDirectional ? 1.2f : 5.0f) * rel, 0.05f, 200.0f);
        e.spotAngle = std::clamp(l.outerAngle * (l.outerAngle < 90.0f ? 2.0f : 1.0f), 5.0f, 170.0f);   // (files give the half angle)
        e.range = std::max(10.0f, length(p - (app.boundsMin + app.boundsMax) * 0.5f) * 3.0f);
        s.lights[s.lightCount++] = e;
    }
    showToast(app, std::to_string(s.lightCount) + " lights from the file - your studio key / fill / rim are still on (Lighting panel)");
}
static void presetChips(App& app);
static void sceneSetupWindow(App& app) {
    if (!app.showSceneSetup) return;
    ImGui::SetNextWindowSize(ImVec2(640 * ImGui::GetStyle().FontScaleDpi, 520 * ImGui::GetStyle().FontScaleDpi), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Scene setup###scenesetup", &app.showSceneSetup)) { ImGui::End(); return; }
    Scene& sc = app.scene;
    ImGui::TextWrapped("What each object is. Stager uses it for framing (F), shadows, physics and the Outliner. "
                       "Drag a material ball or a preset onto an object in the viewport to dress it.");
    if (ImGui::Button("Guess again")) {
        for (int i = 0; i < (int)sc.meshes.size(); i++) { Mesh& m = sc.meshes[i]; if (m.stage == 1 || m.stage == 2 || m.deleted || m.role == 3) continue; int r = guessRole(app, i); if (r != 3) setMeshRole(app, i, r); }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("From the names (cape, floor, fx_trail...) and sizes. Cloth is only set when you pick it.");
    ImGui::Separator();
    const float rowH = ImGui::GetFrameHeightWithSpacing();
    ImGui::BeginChild("##roles", ImVec2(0, std::min(rowH * (float)(sc.meshes.size() + 1), ImGui::GetContentRegionAvail().y * 0.55f)), ImGuiChildFlags_Borders);
    if (ImGui::BeginTable("##rt", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn("Object", ImGuiTableColumnFlags_WidthStretch, 2.0f);
        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthStretch, 1.6f);
        ImGui::TableSetupColumn("Material", ImGuiTableColumnFlags_WidthStretch, 2.0f);
        ImGui::TableSetupColumn("Show", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 2.5f);
        ImGui::TableHeadersRow();
        for (int i = 0; i < (int)sc.meshes.size(); i++) {
            Mesh& m = sc.meshes[i];
            if (m.deleted || m.stage == 1 || m.stage == 2) continue;
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            bool sel = app.selKind == App::SelMesh && app.selIndex == i;
            if (ImGui::Selectable((m.name + (m.skinned ? "  (skinned)" : "")).c_str(), sel)) { app.multi.clear(); selectItem(app, App::SelMesh, i); }
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            int r = m.role;
            if (ImGui::Combo("##role", &r, kRoleNames, 5)) setMeshRole(app, i, r);
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (!m.parts.empty() && m.parts[0].material >= 0 && m.parts[0].material < (int)sc.materials.size()) {
                int cur = m.parts[0].material;
                if (ImGui::BeginCombo("##mat", sc.materials[cur].name.c_str())) {
                    for (int k = 0; k < (int)sc.materials.size(); k++) {
                        ImGui::PushID(k);
                        if (ImGui::Selectable(sc.materials[k].name.c_str(), cur == k)) { for (MeshPart& part : m.parts) part.material = k; app.selMaterial = k; }
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
            }
            ImGui::TableNextColumn();
            ImGui::Checkbox("##vis", &m.visible);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
    ImGui::TextDisabled("Character: framing + body colliders.  Prop: its own list, moves freely.  Set: walls / floors, left out of framing.\nCloth: simulated (paint where it's pinned in Physics).  VFX: glows in its colour, no shadow.");
    ImGui::Separator();
    presetChips(app);
    ImGui::Separator();
    if (!sc.lights.empty()) {
        ImGui::Text("%d light%s in the file", (int)sc.lights.size(), sc.lights.size() == 1 ? "" : "s");
        ImGui::SameLine();
        if (ImGui::Button("Use them")) importFileLights(app);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Replaces the extra lights (Lighting panel) with the file's - placed and aimed like in Maya / Blender.\nBrightness is relative to the file's own (tweak to taste). Up to 8.");
    } else ImGui::TextDisabled("No lights in the file (Maya / Blender lights come across when the FBX export includes them).");
    if (!sc.cameras.empty()) {
        ImGui::Text("%d camera%s in the file:", (int)sc.cameras.size(), sc.cameras.size() == 1 ? "" : "s");
        for (int i = 0; i < (int)sc.cameras.size(); i++) {
            ImGui::PushID(5000 + i);
            ImGui::SameLine();
            if (ImGui::SmallButton(sc.cameras[i].name.c_str())) pickFileCamera(app, i);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Look through it (Timeline > Camera cuts switches between cameras over the shot)");
            ImGui::PopID();
        }
    }
    ImGui::End();
}
// Material presets you drag onto an object in the viewport (it gets its own new material)
static void presetChips(App& app) {
    ImGui::TextDisabled("Material presets - drag onto an object:");
    const int n = 15;   // (kMaterialPresets)
    float x = 0;
    const float avail = ImGui::GetContentRegionAvail().x;
    for (int p = 0; p < n; p++) {
        const float w = ImGui::CalcTextSize(kMaterialPresets[p]).x + ImGui::GetStyle().FramePadding.x * 2;
        if (p > 0) { if (x + w + ImGui::GetStyle().ItemSpacing.x < avail) ImGui::SameLine(); else x = 0; }
        ImGui::PushID(7000 + p);
        ImGui::SmallButton(kMaterialPresets[p]);
        if (ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload("STAGER_PRESET", &p, sizeof(p));
            ImGui::Text("%s", kMaterialPresets[p]);
            ImGui::TextDisabled("Drop on an object: the part under the mouse\n(Shift: the whole object). Keeps its textures.");
            ImGui::EndDragDropSource();
        }
        ImGui::PopID();
        x += w + ImGui::GetStyle().ItemSpacing.x;
    }
}
static void openAny(App& app, const std::string& p) {
    std::string low = p;
    for (char& c : low) c = (char)std::tolower((unsigned char)c);
    if (low.size() > 6 && low.substr(low.size() - 6) == ".stage") openStage(app, p);
    else if (low.size() > 7 && low.substr(low.size() - 7) == ".stager") openScene(app, p);
    else {
        loadFile(app, p); app.scenePath.clear(); addRecent(p);
        sceneSetupGuess(app);   // a Maya / Blender scene: guess what each object is and show Scene setup
    }
}
static void openSceneDialog(App& app) {
    std::string p = openFileDialog(app.hwnd, L"Stages and 3D files (*.stage;*.stager;*.fbx;*.obj)\0*.stage;*.stager;*.fbx;*.obj\0Stager stage (*.stage)\0*.stage\0All files\0*.*\0");
    if (!p.empty()) openAny(app, p);
}

// ---------------------------------------------------------------------------
// Ray tracing switch (with the warning the first time)
// ---------------------------------------------------------------------------
static bool g_askRayTracing = false;
static bool integratedGpu(const App& app) {
    std::string n = app.renderer.gpuName;
    for (char& c : n) c = (char)std::tolower((unsigned char)c);
    return n.find("intel") != std::string::npos || n.find("iris") != std::string::npos || n.find("uhd") != std::string::npos ||
           n.find("radeon(tm) graphics") != std::string::npos || n.find("microsoft basic") != std::string::npos;
}
static void setRayTraced(App& app, bool on) {
    if (!on) { app.settings.rayTraced = false; return; }
    if (!app.rtWarned) { g_askRayTracing = true; return; }
    app.settings.mode = 0;
    app.settings.rayTraced = true;
}
static void rayTracingPopup(App& app) {
    if (g_askRayTracing) { ImGui::OpenPopup("Ray traced mode"); g_askRayTracing = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Ray traced mode", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 34);
        ImGui::TextUnformatted("Ray tracing follows real light paths: soft shadows from the size of each light, real reflections "
                               "and light bouncing between surfaces. Before you switch it on:");
        ImGui::Spacing();
        const char* notes[] = {
            "The picture starts grainy and cleans up while nothing moves. Moving the camera, playing, or changing a setting starts it again.",
            "It is much heavier than the real-time view. Big scenes and high subdivision levels take longer to prepare.",
            "On integrated graphics (Intel Iris / UHD) it can be very slow; Stager lowers the resolution scale to 50% there.",
            "If the screen freezes or flickers, Windows may reset the graphics driver. Lower Resolution scale or Bounces, or switch ray tracing off.",
            "While paused, physics holds still so the image can settle (Ctrl+drag still pulls cloth).",
            "Stylized (toon) shading and outlines are real-time only. Joints draw on top; the helper grid and selection outline are hidden.",
            "Renders use the Render samples setting (Render panel): expect seconds per frame instead of milliseconds."
        };
        for (const char* n : notes) ImGui::BulletText("%s", n);
        if (integratedGpu(app))
            ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.3f, 1), "This app is running on %s, an integrated GPU. Expect it to be slow.", app.renderer.gpuName.c_str());
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        if (ImGui::Button("Turn on ray tracing", ImVec2(ImGui::GetFontSize() * 11, 0))) {
            app.rtWarned = true;
            if (integratedGpu(app)) { app.settings.rtScale = 0.5f; app.settings.rtBounces = 2; }
            setRayTraced(app, true);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(ImGui::GetFontSize() * 6, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

// ---------------------------------------------------------------------------
// Subdivision and vertex snapping
// ---------------------------------------------------------------------------
static void syncSubdivision(App& app) {
    bool changed = false;
    for (int i = 0; i < (int)app.scene.meshes.size(); i++) {
        Mesh& m = app.scene.meshes[i];
        if (m.subdivLevel == m.subdivApplied && (m.subdivLevel == 0 || m.subdivMode == m.subdivModeApplied)) continue;
        app.scene.applySubdivision(i);
        app.renderer.uploadMesh(app.scene, i);
        changed = true;
    }
    if (changed) { app.physics.markDirty(); app.timeJumped = true; }
}

// Posed world positions of every visible mesh of every visible instance.
static void forEachPosedMesh(App& app, const std::function<void(int inst, int mesh, const std::vector<Vec3>& pos)>& fn) {
    std::vector<DrawInstance> inst = buildInstances(app);
    std::vector<Vec3> pos;
    std::vector<Mat4> pal;
    for (size_t ii = 0; ii < inst.size(); ii++) {
        if (!inst[ii].nodeWorld) continue;
        for (size_t mi = 0; mi < app.scene.meshes.size(); mi++) {
            const Mesh& m = app.scene.meshes[mi];
            if (!m.visible) continue;
            Mat4 top = inst[ii].root * m.userXform;
            const std::vector<Vertex>* cloth = mi < inst[ii].cloth.size() ? inst[ii].cloth[mi] : nullptr;
            if (cloth && cloth->size() != m.vertices.size()) cloth = nullptr;
            const std::vector<Mat4>& W = *inst[ii].nodeWorld;
            std::vector<Mat4> rigid;
            if (cloth) rigid.push_back(top);
            else if (m.skinned) { pal.clear(); for (size_t b = 0; b < m.boneNodes.size(); b++) pal.push_back(top * W[m.boneNodes[b]] * m.geometryToBone[b]); }
            else for (size_t k = 0; k < m.instanceNodes.size(); k++) rigid.push_back(top * instanceWorld(W, m, k));
            size_t passes = m.skinned && !cloth ? 1 : rigid.size();
            pos.resize(m.vertices.size());
            for (size_t pass = 0; pass < passes; pass++) {
                for (size_t v = 0; v < m.vertices.size(); v++) {
                    const Vertex& vx = cloth ? (*cloth)[v] : m.vertices[v];
                    Vec3 p(vx.pos[0], vx.pos[1], vx.pos[2]);
                    if (m.skinned && !cloth) {
                        Vec3 r(0, 0, 0);
                        for (int k = 0; k < 4; k++) if (vx.weights[k] > 0 && vx.bones[k] < pal.size()) r += pal[vx.bones[k]].transformPoint(p) * vx.weights[k];
                        pos[v] = r;
                    } else pos[v] = rigid[pass].transformPoint(p);
                }
                fn((int)ii, (int)mi, pos);
            }
        }
    }
}


// ---------------------------------------------------------------------------
// Cloth weight painting, in the viewport: white = simulated, black = stays on the skin
// ---------------------------------------------------------------------------
// The mesh where the skin / its node puts it this frame (no simulation)
static void restPositions(App& app, int mi, std::vector<Vec3>& pos) {
    const Mesh& m = app.scene.meshes[mi];
    const std::vector<Mat4>& W = app.nodeWorld;
    pos.resize(m.vertices.size());
    Mat4 top = m.userXform;
    if (m.skinned) {
        std::vector<Mat4> pal(m.boneNodes.size());
        for (size_t b = 0; b < m.boneNodes.size(); b++) pal[b] = top * W[m.boneNodes[b]] * m.geometryToBone[b];
        for (size_t v = 0; v < m.vertices.size(); v++) {
            const Vertex& vx = m.vertices[v];
            Vec3 p(vx.pos[0], vx.pos[1], vx.pos[2]), r(0, 0, 0);
            for (int k = 0; k < 4; k++) if (vx.weights[k] > 0 && vx.bones[k] < pal.size()) r += pal[vx.bones[k]].transformPoint(p) * vx.weights[k];
            pos[v] = r;
        }
    } else {
        Mat4 g = m.instanceNodes.empty() ? top : top * instanceWorld(W, m, 0);
        for (size_t v = 0; v < m.vertices.size(); v++) pos[v] = g.transformPoint(Vec3(m.vertices[v].pos[0], m.vertices[v].pos[1], m.vertices[v].pos[2]));
    }
}

static void toolbarModelExtras(App& app, float s);   // (the main toolbar's modeling buttons, for the shelf)
#include "Icons.inc"
#include "ModelUI.inc"

// ============================================================================
// Marking menu (Maya): hold the right mouse button over an object, flick or move onto an item,
// let go to run it. Compass items around the mouse, a list of tools under the south item.
// A quick right-click (no hold) opens the full context menu instead.
// ============================================================================
struct MarkingMenu { bool open = false; ImVec2 at; double t0 = 0; };
static MarkingMenu g_mm;
static void markingMenuPress(App& app, ImVec2 at) {
    if (app.selKind != App::SelMesh || app.selIndex < 0 || app.selIndex >= (int)app.scene.meshes.size()) {
        ImGui::OpenPopup("##vpctx");   // lights, nothing...: the ordinary menu
        return;
    }
    g_mm.open = true; g_mm.at = at; g_mm.t0 = ImGui::GetTime();
}
static void frameSelected(App& app);
static void markingMenu(App& app) {
    if (!g_mm.open) return;
    ImGuiIO& io = ImGui::GetIO();
    const bool released = !ImGui::IsMouseDown(ImGuiMouseButton_Right);
    const int mi = app.selKind == App::SelMesh ? app.selIndex : -1;
    if (mi < 0 || mi >= (int)app.scene.meshes.size()) { g_mm.open = false; return; }
    Mesh& m = app.scene.meshes[mi];
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const ImVec2 c = g_mm.at;
    const float dx = io.MousePos.x - c.x, dy = io.MousePos.y - c.y, dist = std::sqrt(dx * dx + dy * dy);
    // quick click without moving: the full menu
    if (released && ImGui::GetTime() - g_mm.t0 < 0.25 && dist < 6 * dpi) { g_mm.open = false; ImGui::OpenPopup("##vpctx"); return; }

    struct Item { std::string label; std::function<void()> run; bool on = false; int dir = -1; ImVec2 a, b; };
    std::vector<Item> items;
    const int mode = msOn() ? g_ms.mode : 0;
    // compass: 0 N, 1 NE, 2 E, 3 SE, 4 S, 5 SW, 6 W, 7 NW (Maya's component layout)
    items.push_back({ "Edge", [&] { setModelMode(app, 2); }, mode == 2, 0 });
    items.push_back({ "Object Mode", [&] { setModelMode(app, 0); }, mode == 0 && g_ms.tool < 2, 1 });
    items.push_back({ "Face", [&] { setModelMode(app, 3); }, mode == 3, 2 });
    items.push_back({ "UV Editor", [&] { app.showUV = true; msBegin(app, mi, g_ms.mode); }, false, 3 });
    items.push_back({ "Frame Selection", [&] { frameSelected(app); }, false, 4 });
    items.push_back({ "Texture Paint", [&] { g_ms.tool = g_ms.tool == 3 ? 0 : 3; if (g_ms.tool == 3) { g_ms.mode = 0; app.showModeling = true; } }, g_ms.tool == 3, 5 });
    items.push_back({ "Vertex", [&] { setModelMode(app, 1); }, mode == 1, 6 });
    items.push_back({ "Quad Draw", [&] {
        if (g_ms.tool == 2) { g_ms.tool = 0; g_ms.live = -1; g_ms.dots.clear(); }
        else { if (msOn()) g_ms.mode = 0; g_ms.mesh = -1; g_ms.em = mdl::EditMesh(); g_ms.tool = 2; g_ms.live = mi; g_ms.dots.clear(); app.showModeling = true; }
    }, g_ms.tool == 2, 7 });
    // list under the south item: what you can do in this mode
    if (mode > 0 && msOn()) {
        items.push_back({ "Extrude   Ctrl+E", [&] { msExtrude(app); } });
        items.push_back({ "Bridge", [&] { msBridge(app); } });
        items.push_back({ "Insert Edge Loop", [&] { g_ms.tool = g_ms.tool == 1 ? 0 : 1; }, g_ms.tool == 1 });
        items.push_back({ "Merge", [&] { msMerge(app, false); } });
        items.push_back({ "Merge to Center", [&] { msMerge(app, true); } });
        items.push_back({ "Fill Hole", [&] { msOp(app, "Fill hole", [&] { return mdl::fillHoles(g_ms.em, msSelPoints()) > 0; }); } });
        if (mode == 3) items.push_back({ "Flip", [&] { msOp(app, "Flip", [&] { mdl::flipFaces(g_ms.em, g_ms.selF); return true; }); } });
        items.push_back({ "Average (relax)", [&] { msOp(app, "Relax", [&] { mdl::relax(g_ms.em, msSelPoints(), g_ms.relaxIterations); return true; }); } });
        items.push_back({ "Delete   Del", [&] { msDelete(app); } });
        items.push_back({ "Select All", [&] { msSelectAll(); } });
        items.push_back({ "Grow Selection   >", [&] { msGrow(true); } });
        items.push_back({ "Shrink Selection   <", [&] { msGrow(false); } });
        items.push_back({ "Soft Select   B", [&] { g_ms.soft = !g_ms.soft; }, g_ms.soft });
    } else {
        items.push_back({ "Smooth preview: Off   1", [&] { setSmoothPreview(app, 0); }, m.subdivLevel == 0 });
        items.push_back({ "Smooth preview: Smooth   2", [&] { setSmoothPreview(app, 1); }, m.subdivLevel == 1 });
        items.push_back({ "Smooth preview: Smoother   3", [&] { setSmoothPreview(app, 2); }, m.subdivLevel >= 2 });
        items.push_back({ "Edit its material", [&] { if (!m.parts.empty()) { app.showMaterials = true; app.selMaterial = m.parts[0].material; } } });
        items.push_back({ "Hide", [&] { m.visible = false; } });
        items.push_back({ m.locked ? "Unlock" : "Lock (can't be clicked)", [&] { m.locked = !m.locked; } });
        items.push_back({ "Delete   Del", [&] { deleteSelected(app); } });
    }
    items.push_back({ "More...", [&] { ImGui::OpenPopup("##vpctx"); } });

    // layout
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float R = 105 * dpi, padX = 9 * dpi, padY = 4 * dpi, fs = ImGui::GetFontSize();
    float listY = 0, listW = 0;
    for (Item& it : items) if (it.dir < 0) listW = std::max(listW, ImGui::CalcTextSize(it.label.c_str()).x);
    for (Item& it : items) {
        const ImVec2 ts = ImGui::CalcTextSize(it.label.c_str());
        const float w = (it.dir < 0 ? listW : ts.x) + padX * 2, h = fs + padY * 2;
        ImVec2 mid;
        if (it.dir >= 0) {
            const float ang = it.dir * 3.14159265f / 4.0f;   // clockwise from north
            mid = ImVec2(c.x + std::sin(ang) * R * (it.dir % 2 ? 1.15f : 1.0f), c.y - std::cos(ang) * R * (it.dir % 4 == 0 ? 0.8f : 0.75f));
        } else {
            if (listY == 0) listY = c.y + R * 0.8f + h * 1.1f;
            mid = ImVec2(c.x, listY + h * 0.5f);
            listY += h + 1 * dpi;
        }
        it.a = ImVec2(mid.x - w * 0.5f, mid.y - h * 0.5f); it.b = ImVec2(mid.x + w * 0.5f, mid.y + h * 0.5f);
    }
    // which one: under the mouse, else a flick in that direction
    int hot = -1;
    for (int i = 0; i < (int)items.size(); i++) if (io.MousePos.x >= items[i].a.x && io.MousePos.x <= items[i].b.x && io.MousePos.y >= items[i].a.y && io.MousePos.y <= items[i].b.y) hot = i;
    if (hot < 0 && dist > 40 * dpi && io.MousePos.y < c.y + R * 0.8f + fs) {
        float ang = std::atan2(dx, -dy);   // clockwise from north
        int dir = ((int)std::lround(ang / (3.14159265f / 4.0f)) + 8) % 8;
        for (int i = 0; i < (int)items.size(); i++) if (items[i].dir == dir) hot = i;
    }
    if (released) {
        g_mm.open = false;
        if (hot >= 0) items[hot].run();
        return;
    }
    dl->AddCircleFilled(c, 4 * dpi, IM_COL32(255, 255, 255, 200));
    dl->AddLine(c, io.MousePos, IM_COL32(255, 255, 255, 110), 1.5f);
    for (int i = 0; i < (int)items.size(); i++) {
        const Item& it = items[i];
        const bool h = i == hot;
        dl->AddRectFilled(it.a, it.b, h ? IM_COL32(70, 120, 200, 245) : IM_COL32(48, 50, 56, 235), 3 * dpi);
        dl->AddRect(it.a, it.b, it.on ? IM_COL32(120, 180, 255, 255) : IM_COL32(20, 20, 24, 255), 3 * dpi, 0, it.on ? 1.5f : 1.0f);
        dl->AddText(ImVec2(it.a.x + padX, it.a.y + padY), it.on ? IM_COL32(150, 200, 255, 255) : IM_COL32(230, 230, 235, 255), it.label.c_str());
    }
    dl->AddText(ImVec2(c.x - ImGui::CalcTextSize(m.name.c_str()).x * 0.5f, c.y - R * 0.8f - fs * 2.4f), IM_COL32(200, 200, 205, 200), m.name.c_str());
}

// The colour set the smear mask lives in (-1: none yet)
static int smearSet(const Mesh& m) {
    for (size_t k = 0; k < m.colorSetNames.size(); k++) if (m.colorSetNames[k] == "smear (painted)") return (int)k;
    return -1;
}
// The colour value the painted weight lives in
static float* paintSlot(App& app, int mi, size_t v) {
    Mesh& m = app.scene.meshes[mi];
    size_t sets = m.colorSetNames.size();
    if (app.paint.target == 1) return &m.colors[(v * sets + std::max(0, smearSet(m))) * 4];
    const ClothMeshSettings& cs = app.physics.clothMeshes[mi];
    return &m.colors[(v * sets + cs.colorSet) * 4 + std::clamp(cs.channel, 0, 3)];
}
static bool paintInvert(App& app, int mi) { return app.paint.target == 0 && app.physics.clothMeshes[mi].invert; }
static float skinWeight(const Vertex& vx, int b) { float w = 0; for (int k = 0; k < 4; k++) if (vx.weights[k] > 0 && vx.bones[k] == b) w += vx.weights[k]; return w; }
// Sets bone b's weight at a vertex; the others share what's left (in proportion), keeping the 4 biggest
static void setSkinWeight(Vertex& vx, int b, float w, int fallback = -1) {
    w = std::clamp(w, 0.0f, 1.0f);
    float others = 0;
    for (int k = 0; k < 4; k++) if (vx.bones[k] != b) others += vx.weights[k];
    std::vector<std::pair<float, int>> inf;
    for (int k = 0; k < 4; k++) if (vx.bones[k] != b && vx.weights[k] > 0) inf.push_back({ others > 1e-6f ? vx.weights[k] / others * (1 - w) : 0.0f, vx.bones[k] });
    if (others <= 1e-6f && w < 1.0f) {   // nothing else on it: the rest goes to the parent joint (else it stays)
        if (fallback >= 0 && fallback != b) inf.push_back({ 1.0f - w, fallback });
        else w = 1.0f;
    }
    inf.push_back({ w, b });
    std::sort(inf.begin(), inf.end(), [](auto& x, auto& y) { return x.first > y.first; });
    float sum = 0;
    for (int k = 0; k < 4; k++) { if (k < (int)inf.size()) { vx.bones[k] = (uint16_t)inf[k].second; vx.weights[k] = inf[k].first; sum += inf[k].first; } else { vx.bones[k] = 0; vx.weights[k] = 0; } }
    if (sum > 1e-6f) for (int k = 0; k < 4; k++) vx.weights[k] /= sum;
}
static float paintWeight(App& app, int mi, size_t v) {
    if (app.paint.target == 2) return skinWeight(app.scene.meshes[mi].vertices[v], app.paint.joint);
    float w = *paintSlot(app, mi, v);
    return paintInvert(app, mi) ? 1.0f - w : w;
}
static void setPaintWeight(App& app, int mi, size_t v, float w) {
    w = std::clamp(w, 0.0f, 1.0f);
    if (app.paint.target == 2) {
        const Mesh& sm = app.scene.meshes[mi];
        int fb = -1;   // the joint's parent, as one of this mesh's bones
        if (app.paint.joint < (int)sm.boneNodes.size()) {
            int node = sm.boneNodes[app.paint.joint];
            for (int up = node >= 0 && node < (int)app.scene.nodeParents.size() ? app.scene.nodeParents[node] : -1; up >= 0 && fb < 0; up = app.scene.nodeParents[up])
                for (size_t k = 0; k < sm.boneNodes.size(); k++) if (sm.boneNodes[k] == up) { fb = (int)k; break; }
        }
        setSkinWeight(app.scene.meshes[mi].vertices[v], app.paint.joint, w, fb);
        app.paint.skinDirty = true;
        return;
    }
    *paintSlot(app, mi, v) = paintInvert(app, mi) ? 1.0f - w : w;
    if (app.paint.target == 1) app.paint.smearDirty = true;
}
// Adds a colour set to a mesh, every point set to `fill` (alpha 1). Returns its index, or -1 if the mesh has 4 already.
static int addColorSet(Mesh& m, const char* name, float fill) {
    const int sets = (int)m.colorSetNames.size();
    if (sets >= 4) return -1;
    std::vector<float> colors((size_t)m.vertices.size() * (sets + 1) * 4, 0.0f);
    for (size_t v = 0; v < m.vertices.size(); v++) {
        for (int k = 0; k < sets * 4 && (v * sets * 4 + k) < m.colors.size(); k++) colors[v * (sets + 1) * 4 + k] = m.colors[v * sets * 4 + k];
        float* c = &colors[v * (sets + 1) * 4 + sets * 4];
        c[0] = c[1] = c[2] = fill; c[3] = 1.0f;
    }
    m.colors.swap(colors);
    m.colorSetNames.push_back(name);
    return sets;
}

static void startPaint(App& app, int mi, int target) {
    if (mi < 0 || mi >= (int)app.scene.meshes.size()) return;
    Mesh& m = app.scene.meshes[mi];
    if (m.subdivLevel > 0 || !m.baseVertices.empty()) {   // paint the real mesh, not the smoothed preview
        m.subdivLevel = 0;
        app.scene.applySubdivision(mi);
        app.renderer.uploadMesh(app.scene, mi);
        m.baseVertices.clear(); m.baseIndices.clear(); m.baseParts.clear(); m.baseColors.clear(); m.baseControlPoint.clear(); m.subdivApplied = 0;
    }
    if (app.physics.clothMeshes.size() < app.scene.meshes.size()) app.physics.clothMeshes.resize(app.scene.meshes.size()); app.physics.meshColliders.resize(app.scene.meshes.size(), 0);
    const int sets = (int)m.colorSetNames.size();
    if (target == 2) {   // skin weights (the mesh must be skinned)
        if (!m.skinned || m.boneNodes.empty()) { app.message = "Paint Skin Weights needs a skinned mesh.\nBind it first: Rigging Toolkit > Bind Skin."; return; }
        app.paint.target = 2;
        app.paint.active = true;
        app.paint.mesh = mi;
        app.paint.joint = std::clamp(app.paint.joint, 0, (int)m.boneNodes.size() - 1);
        app.paint.physicsWas = app.physics.settings.enabled;
        app.physics.settings.enabled = false;
        app.playing = false;
        app.gizmoOp = 3;
        app.showRigging = true;
        selectItem(app, App::SelMesh, mi);
        return;
    }
    if (target == 1) {   // smear mask: starts all white (smears everywhere, like before) - paint black where it mustn't
        if (smearSet(m) < 0 || m.colors.size() < m.vertices.size() * sets * 4) {
            if (m.colors.size() < m.vertices.size() * sets * 4) { m.colors.clear(); m.colorSetNames.clear(); }
            if (addColorSet(m, "smear (painted)", 1.0f) < 0) { app.message = "This mesh already has 4 colour sets, the most it can hold.\nRemove one in Maya to paint a smear mask."; return; }
            app.renderer.uploadSmearMask(app.scene, mi);
        }
        app.paint.target = 1;
        app.paint.active = true;
        app.paint.mesh = mi;
        app.paint.value = 0.0f;
        app.playing = false;
        app.gizmoOp = 3;
        app.settings.smear = true;
        selectItem(app, App::SelMesh, mi);
        return;
    }
    ClothMeshSettings& cs = app.physics.clothMeshes[mi];
    bool haveSet = cs.enabled && sets > 0 && cs.colorSet < sets && m.colors.size() >= m.vertices.size() * sets * 4;
    if (!haveSet) {   // a new colour set, all black: nothing moves until you paint it
        if (m.colors.size() < m.vertices.size() * sets * 4) { m.colors.clear(); m.colorSetNames.clear(); }
        int k = addColorSet(m, "cloth (painted)", 0.0f);
        if (k < 0) { app.message = "This mesh already has 4 colour sets, the most it can hold.\nPick one of them as the cloth weights in Physics."; return; }
        cs.enabled = true;
        cs.colorSet = k;
        cs.channel = 0;
        cs.invert = false;
        if (cs.maxDistance <= 0.0f) cs.maxDistance = 0.5f;
    }
    app.paint.target = 0;
    app.paint.active = true;
    app.paint.mesh = mi;
    app.paint.physicsWas = app.physics.settings.enabled;
    app.physics.settings.enabled = false;   // paint on the still mesh
    app.playing = false;
    app.gizmoOp = 3;
    selectItem(app, App::SelMesh, mi);
}
static void endPaint(App& app) {
    if (!app.paint.active) return;
    app.paint.active = false;
    if (app.paint.target == 1) { app.renderer.uploadSmearMask(app.scene, app.paint.mesh); app.paint.smearDirty = false; return; }
    if (app.paint.target == 2) {
        app.physics.settings.enabled = app.paint.physicsWas; app.physics.markDirty();
        app.scene.meshes[app.paint.mesh].edited = true;   // the weights are saved with the scene
        return;
    }
    app.physics.settings.enabled = true;
    (void)app.paint.physicsWas;
    app.physics.markDirty();
    clearSimCache(app);
    app.timeJumped = true;
}


// Draws the weights on the mesh and paints where the left mouse button drags. Returns true when
// it used the mouse (so the viewport doesn't also select / box select).
static bool paintViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered) {
    if (!app.paint.active) return false;
    const int mi = app.paint.mesh;
    if (mi < 0 || mi >= (int)app.scene.meshes.size()) { app.paint.active = false; return false; }
    const Mesh& m = app.scene.meshes[mi];
    ImGuiIO& io = ImGui::GetIO();
    std::vector<Vec3> pos;
    restPositions(app, mi, pos);
    Mat4 vp = cam.proj * cam.view;
    std::vector<ImVec2> sp(pos.size());
    std::vector<float> sw(pos.size());
    for (size_t v = 0; v < pos.size(); v++) {
        const Vec3& p = pos[v];
        float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
        float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
        float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
        sw[v] = w;
        if (w > 1e-6f) sp[v] = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
    }
    // Weight map: black (stays on the skin) -> white (fully simulated), over the shaded mesh
    auto col = [&](size_t v) {
        float w = paintWeight(app, mi, v);
        int c = (int)(w * 255.0f);
        return IM_COL32(c, (int)(c * 0.85f + 30 * (1 - w)), (int)(c * 0.7f + 90 * (1 - w)), 190);
    };
    const size_t triCount = m.indices.size() / 3;
    size_t drawn = 0;
    std::vector<uint32_t> front;
    front.reserve(triCount);
    for (size_t t = 0; t < triCount; t++) {
        uint32_t a = m.indices[t * 3], b = m.indices[t * 3 + 1], c = m.indices[t * 3 + 2];
        if (sw[a] <= 1e-6f || sw[b] <= 1e-6f || sw[c] <= 1e-6f) continue;
        float cr = (sp[b].x - sp[a].x) * (sp[c].y - sp[a].y) - (sp[b].y - sp[a].y) * (sp[c].x - sp[a].x);
        if (cr >= 0) continue;   // facing away (y points down on screen, so front faces wind negative)
        front.push_back((uint32_t)t);
    }
    {   // in chunks: ImGui's draw list indices are 16-bit
        ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
        for (size_t start = 0; start < front.size(); start += 20000) {
            size_t n = std::min<size_t>(20000, front.size() - start);
            dl->PrimReserve((int)n * 3, (int)n * 3);
            for (size_t k2 = start; k2 < start + n; k2++)
                for (int k = 0; k < 3; k++) { uint32_t v = m.indices[front[k2] * 3 + k]; dl->PrimVtx(sp[v], uv, col(v)); drawn++; }
        }
    }
    // Brush: the hit point under the mouse
    float nx = (io.MousePos.x - origin.x) / app.viewportW * 2.0f - 1.0f, ny = 1.0f - (io.MousePos.y - origin.y) / app.viewportH * 2.0f;
    Vec3 ro, rd;
    mouseRay(cam, nx, ny, ro, rd);
    float best = 1e30f;
    for (size_t t = 0; t < triCount; t++) {
        float d;
        if (rayTriangle(ro, rd, pos[m.indices[t * 3]], pos[m.indices[t * 3 + 1]], pos[m.indices[t * 3 + 2]], d) && d < best) best = d;
    }
    const float radius = app.paint.radius * sceneRadius(app);
    bool used = false;
    if (best < 1e29f && hovered) {
        Vec3 hit = ro + rd * best;
        // circle on screen: project a point one radius to the side
        Vec3 right(cam.view.m[0][0], cam.view.m[0][1], cam.view.m[0][2]);
        auto proj = [&](const Vec3& p) {
            float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
            float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
            float w = std::max(1e-6f, vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3]);
            return ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
        };
        ImVec2 c = proj(hit), e = proj(hit + right * radius);
        float r = std::sqrt((e.x - c.x) * (e.x - c.x) + (e.y - c.y) * (e.y - c.y));
        ImU32 ring = io.KeyCtrl ? IM_COL32(90, 160, 255, 230) : io.KeyShift ? IM_COL32(120, 230, 140, 230) : IM_COL32(255, 170, 60, 230);
        dl->AddCircle(c, r, ring, 48, 2.0f);
        dl->AddCircle(c, r * 0.5f, (ring & 0x00FFFFFF) | 0x60000000, 32, 1.0f);
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && !io.KeyAlt && (app.paint.stroke || ImGui::IsMouseClicked(ImGuiMouseButton_Left))) {
            if (!app.paint.stroke) pushGeoUndo(app, mi, app.paint.target == 2 ? "skin weights" : app.paint.target == 1 ? "smear paint" : "cloth paint");   // one undo step per stroke
            app.paint.stroke = true;
            used = true;
            // Ctrl erases (paints black), Shift smooths, else paints the chosen value
            float target = io.KeyCtrl ? 0.0f : app.paint.value;
            float k = std::clamp(app.paint.strength, 0.01f, 1.0f) * std::min(1.0f, io.DeltaTime * 12.0f);
            std::vector<size_t> in;
            float avg = 0, wsum = 0;
            for (size_t v = 0; v < pos.size(); v++) {
                float d = length(pos[v] - hit);
                if (d >= radius) continue;
                in.push_back(v);
                avg += paintWeight(app, mi, v); wsum += 1;
            }
            avg = wsum > 0 ? avg / wsum : 0;
            for (size_t v : in) {
                float d = length(pos[v] - hit) / radius;
                float fall = 1.0f - d * d * (3 - 2 * d);   // smooth edge
                float w = paintWeight(app, mi, v);
                float to = io.KeyShift ? avg : target;
                if (app.paint.target == 2 && !io.KeyShift && !io.KeyCtrl) {   // Maya's paint operations
                    if (app.paint.op == 1) to = w + app.paint.value;
                    else if (app.paint.op == 2) to = w * app.paint.value;
                    else if (app.paint.op == 3) to = avg;
                }
                setPaintWeight(app, mi, v, w + (to - w) * k * fall);
            }
        }
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) app.paint.stroke = false;
    if (app.paint.stroke) used = true;
    if (app.paint.smearDirty) { app.renderer.uploadSmearMask(app.scene, mi); app.paint.smearDirty = false; }
    if (app.paint.skinDirty) { app.renderer.uploadMesh(app.scene, mi); app.paint.skinDirty = false; }
    // [ and ] change the brush size (like Photoshop / Substance)
    if (!io.WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) app.paint.radius = std::max(0.005f, app.paint.radius / 1.2f);
        if (ImGui::IsKeyPressed(ImGuiKey_RightBracket)) app.paint.radius = std::min(1.0f, app.paint.radius * 1.2f);
        if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_Enter)) endPaint(app);
    }
    (void)drawn;
    return used || (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt);
}


// Component display (Maya's vertex / edge / face modes) on the selected mesh: points, edges
// and face centres facing the camera.
static void componentOverlay(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam) {
    if (!(app.showVerts || app.showEdges || app.showFaces) || app.selKind != App::SelMesh) return;
    const int mi = app.selIndex;
    if (mi < 0 || mi >= (int)app.scene.meshes.size() || app.scene.meshes[mi].deleted || !app.scene.meshes[mi].visible) return;
    const Mesh& m = app.scene.meshes[mi];
    std::vector<Vec3> pos;
    restPositions(app, mi, pos);
    const size_t nv = pos.size();
    Mat4 vp = cam.proj * cam.view;
    std::vector<ImVec2> sp(nv);
    std::vector<char> ok(nv, 0), front(nv, 0);
    for (size_t v = 0; v < nv; v++) {
        const Vec3& p = pos[v];
        float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
        float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
        float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
        if (w <= 1e-6f) continue;
        ok[v] = 1;
        sp[v] = ImVec2(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
    }
    // facing: normals from the posed triangles
    std::vector<Vec3> n(nv, Vec3(0, 0, 0));
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        uint32_t a = m.indices[t], b = m.indices[t + 1], c = m.indices[t + 2];
        Vec3 fn = cross(pos[b] - pos[a], pos[c] - pos[a]);
        n[a] += fn; n[b] += fn; n[c] += fn;
    }
    Vec3 viewDir(-cam.view.m[2][0], -cam.view.m[2][1], -cam.view.m[2][2]);   // camera forward
    auto facing = [&](const Vec3& p, const Vec3& nn) {
        Vec3 toCam = cam.ortho ? viewDir * -1.0f : cam.position - p;
        return dot(nn, toCam) > 0;
    };
    for (size_t v = 0; v < nv; v++) front[v] = ok[v] && facing(pos[v], n[v]);
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    if (app.showEdges) {
        const ImU32 ec = IM_COL32(80, 170, 255, 230);
        if (!m.wireIndices.empty()) {
            for (size_t e = 0; e + 1 < m.wireIndices.size(); e += 2) {
                uint32_t a = m.wireIndices[e], b = m.wireIndices[e + 1];
                if (front[a] && front[b]) dl->AddLine(sp[a], sp[b], ec, 1.0f);
            }
        } else {
            for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
                for (int k = 0; k < 3; k++) {
                    uint32_t a = m.indices[t + k], b = m.indices[t + (k + 1) % 3];
                    if (a < b && front[a] && front[b]) dl->AddLine(sp[a], sp[b], ec, 1.0f);
                }
        }
    }
    if (app.showFaces) {
        const ImU32 fc = IM_COL32(120, 220, 255, 230);
        const float r = 2.2f * dpi;
        auto dot3 = [&](const Vec3& c, const Vec3& fn) {
            if (!facing(c, fn)) return;
            float x = vp.m[0][0] * c.x + vp.m[0][1] * c.y + vp.m[0][2] * c.z + vp.m[0][3];
            float y = vp.m[1][0] * c.x + vp.m[1][1] * c.y + vp.m[1][2] * c.z + vp.m[1][3];
            float w = vp.m[3][0] * c.x + vp.m[3][1] * c.y + vp.m[3][2] * c.z + vp.m[3][3];
            if (w <= 1e-6f) return;
            ImVec2 q(origin.x + (x / w * 0.5f + 0.5f) * app.viewportW, origin.y + (0.5f - y / w * 0.5f) * app.viewportH);
            dl->AddRectFilled(ImVec2(q.x - r, q.y - r), ImVec2(q.x + r, q.y + r), fc);
        };
        if (m.subdivApplied == 0 && !m.faceSizes.empty()) {   // polygon centres
            size_t s0 = 0;
            for (size_t f = 0; f < m.faceSizes.size(); f++) {
                Vec3 c(0, 0, 0);
                for (uint32_t k = 0; k < m.faceSizes[f]; k++) c += pos[m.faceVerts[s0 + k]];
                c = c * (1.0f / m.faceSizes[f]);
                const uint32_t a = m.faceVerts[s0], b = m.faceVerts[s0 + 1], d = m.faceVerts[s0 + 2];
                dot3(c, cross(pos[b] - pos[a], pos[d] - pos[a]));
                s0 += m.faceSizes[f];
            }
        } else {
            for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
                uint32_t a = m.indices[t], b = m.indices[t + 1], c = m.indices[t + 2];
                dot3((pos[a] + pos[b] + pos[c]) * (1.0f / 3.0f), cross(pos[b] - pos[a], pos[c] - pos[a]));
            }
        }
    }
    if (app.showVerts) {
        const ImU32 vc = IM_COL32(230, 90, 255, 255);
        const float r = 2.0f * dpi;
        std::vector<char> drawn(nv, 0);
        std::unordered_set<uint64_t> seen;   // seam copies sit on top of each other: draw once
        for (size_t v = 0; v < nv; v++) {
            if (!front[v]) continue;
            uint64_t k = ((uint64_t)(int64_t)std::lround(sp[v].x) << 32) ^ (uint32_t)std::lround(sp[v].y);
            if (!seen.insert(k).second) continue;
            dl->AddRectFilled(ImVec2(sp[v].x - r, sp[v].y - r), ImVec2(sp[v].x + r, sp[v].y + r), vc);
        }
    }
}

// The floating paint panel (top left of the viewport)
static void paintPanel(App& app, ImVec2 origin) {
    if (!app.paint.active) return;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    ImGui::SetNextWindowPos(ImVec2(origin.x + 12 * dpi, origin.y + 48 * dpi), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.9f);
    ImGui::Begin("##paintpanel", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                          ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    const int mi = app.paint.mesh;
    if (app.paint.target == 2) {
        const Mesh& pm = app.scene.meshes[mi];
        int node = app.paint.joint < (int)pm.boneNodes.size() ? pm.boneNodes[app.paint.joint] : -1;
        ImGui::Text("Skin weights: %s  -  joint %s", pm.name.c_str(), node >= 0 && node < (int)app.scene.nodeNames.size() ? app.scene.nodeNames[node].c_str() : "?");
        ImGui::TextDisabled("White = fully on this joint. Pick joints in the Rigging Toolkit.");
        const char* ops[] = { "Replace", "Add", "Scale", "Smooth" };
        for (int i = 0; i < 4; i++) { if (i) ImGui::SameLine(); if (ImGui::RadioButton(ops[i], app.paint.op == i)) app.paint.op = i; }
    } else if (app.paint.target == 1) {
        ImGui::Text("Paint the smear mask: %s", app.scene.meshes[mi].name.c_str());
        ImGui::TextDisabled("White = smears, black = never smears");
    } else {
        ImGui::Text("Paint cloth weights: %s", app.scene.meshes[mi].name.c_str());
        ImGui::TextDisabled("White = simulated, black = stays on the skin");
    }
    if (app.paint.target == 0) {   // cloth: the two brushes you need
        if (ImGui::RadioButton("Pin (black)", app.paint.value < 0.5f)) app.paint.value = 0.0f;
        ImGui::SameLine();
        if (ImGui::RadioButton("Loose (white)", app.paint.value >= 0.5f)) app.paint.value = 1.0f;
        ImGui::SameLine();
        if (ImGui::SmallButton("Pin top")) pinClothTop(app, mi, 0.06f);
    }
    ImGui::SetNextItemWidth(180 * dpi); ImGui::SliderFloat("Value", &app.paint.value, 0.0f, 1.0f, "%.2f");
    ImGui::SetNextItemWidth(180 * dpi); ImGui::SliderFloat("Radius", &app.paint.radius, 0.005f, 0.5f, "%.3f", ImGuiSliderFlags_Logarithmic);
    ImGui::SetNextItemWidth(180 * dpi); ImGui::SliderFloat("Strength", &app.paint.strength, 0.05f, 1.0f, "%.2f");
    if (ImGui::Button("Fill")) { pushGeoUndo(app, mi, "paint fill"); for (size_t v = 0; v < app.scene.meshes[mi].vertices.size(); v++) setPaintWeight(app, mi, v, app.paint.value); }
    ImGui::SameLine();
    if (ImGui::Button("Clear")) { pushGeoUndo(app, mi, "paint clear"); for (size_t v = 0; v < app.scene.meshes[mi].vertices.size(); v++) setPaintWeight(app, mi, v, 0.0f); }
    ImGui::SameLine();
    if (ImGui::Button("Invert")) { pushGeoUndo(app, mi, "paint invert"); for (size_t v = 0; v < app.scene.meshes[mi].vertices.size(); v++) setPaintWeight(app, mi, v, 1.0f - paintWeight(app, mi, v)); }
    ImGui::SameLine();
    if (ImGui::Button("Smooth")) {   // average each point with the others on its triangles
        pushGeoUndo(app, mi, "paint smooth");
        const Mesh& m = app.scene.meshes[mi];
        std::vector<float> sum(m.vertices.size(), 0.0f), cnt(m.vertices.size(), 0.0f);
        for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
            for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++) { sum[m.indices[t + a]] += paintWeight(app, mi, m.indices[t + b]); cnt[m.indices[t + a]] += 1; }
        for (size_t v = 0; v < m.vertices.size(); v++) if (cnt[v] > 0) setPaintWeight(app, mi, v, sum[v] / cnt[v]);
    }
    ImGui::TextDisabled("Drag: paint   Ctrl: erase   Shift: smooth   [ ]: size\nAlt + drag / middle mouse: orbit");
    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_SliderGrab]);
    if (ImGui::Button("Done (Enter)", ImVec2(-1, 0))) endPaint(app);
    ImGui::PopStyleColor();
    ImGui::End();
}

// Closest vertex to the mouse on screen (within ~30 px). excludeInst: -2 none; with excludeMesh -1 the whole instance.
static bool nearestVertex(App& app, const CameraView& cam, ImVec2 origin, ImVec2 mouse, int excludeInst, int excludeMesh, Vec3& out) {
    Mat4 vp = cam.proj * cam.view;
    float best = 30.0f * 30.0f * ImGui::GetStyle().FontScaleDpi * ImGui::GetStyle().FontScaleDpi;
    bool found = false;
    forEachPosedMesh(app, [&](int ii, int mi, const std::vector<Vec3>& pos) {
        if (ii == excludeInst && (excludeMesh < 0 || excludeMesh == mi)) return;
        for (const Vec3& p : pos) {
            float x = vp.m[0][0] * p.x + vp.m[0][1] * p.y + vp.m[0][2] * p.z + vp.m[0][3];
            float y = vp.m[1][0] * p.x + vp.m[1][1] * p.y + vp.m[1][2] * p.z + vp.m[1][3];
            float w = vp.m[3][0] * p.x + vp.m[3][1] * p.y + vp.m[3][2] * p.z + vp.m[3][3];
            if (w <= 1e-5f) continue;
            float sx = origin.x + (x / w * 0.5f + 0.5f) * app.viewportW;
            float sy = origin.y + (0.5f - y / w * 0.5f) * app.viewportH;
            float d2 = (sx - mouse.x) * (sx - mouse.x) + (sy - mouse.y) * (sy - mouse.y);
            if (d2 < best) { best = d2; out = p; found = true; }
        }
    });
    return found;
}

// ---------------------------------------------------------------------------
// Materials: presets and thumbnail keys
// ---------------------------------------------------------------------------
const char* kMaterialPresets[] = { "Default", "Skin", "Plastic (glossy)", "Metal", "Car paint / lacquer", "Cloth / fabric",
                                          "Hair (realistic)", "Stylized hair", "Eye / wet", "Velvet", "Iridescent (soap / oil)", "Iridescent metal",
                                          "Glass", "Crystal / diamond (dispersion)", "Water" };
static void applyMaterialPreset(Material& m, int p) {
    std::string name = m.name;
    int tex[TexSlotCount];
    std::memcpy(tex, m.tex, sizeof(tex));
    int baseTex = m.texture;
    float base[4];
    std::memcpy(base, m.baseColor, sizeof(base));
    Material d;
    m = d;
    m.name = name; std::memcpy(m.tex, tex, sizeof(tex)); m.texture = baseTex; std::memcpy(m.baseColor, base, sizeof(base));
    m.preset = p;
    switch (p) {
    case 1: m.roughness = 0.45f; m.specular = 0.7f; m.subsurface = 0.6f; m.subsurfaceRadius = 0.6f;
            m.translucency = 0.5f; m.translucencyDepth = 0.02f; m.translucencyColor[0] = 1.0f; m.translucencyColor[1] = 0.35f; m.translucencyColor[2] = 0.22f; break;
    case 2: m.roughness = 0.22f; m.specular = 1.0f; break;
    case 3: m.metallic = 1.0f; m.roughness = 0.3f; break;
    case 4: m.roughness = 0.45f; m.coat = 1.0f; m.coatRoughness = 0.04f; break;
    case 5: m.roughness = 0.9f; m.specular = 0.3f; m.sheen = 0.5f; m.sheenRoughness = 0.6f; break;
    case 6: m.shading = 1; m.roughness = 0.6f; m.specular = 0.6f; m.alphaCutout = true; m.alphaToCoverage = true; m.doubleSided = true;
            m.subsurface = 0.3f; m.subsurfaceRadius = 0.5f; m.subsurfaceColor[0] = 0.85f; m.subsurfaceColor[1] = 0.55f; m.subsurfaceColor[2] = 0.35f;   // light through the strands
            m.translucency = 0.5f; m.translucencyDepth = 0.05f;   // back-lit hair glows
            m.translucencyColor[0] = 1.0f; m.translucencyColor[1] = 0.85f; m.translucencyColor[2] = 0.65f; break;
    case 7:   // tips are not cut by default: on a sculpted hair mesh (not cards) cutting would eat the whole mesh
        m.shading = 2; m.roughness = 0.35f; m.doubleSided = true; m.fresnel = 0.12f; m.fresnelPower = 4.0f; m.shCut = 0.0f;
        m.baseColor[0] = m.baseColor[1] = m.baseColor[2] = 1.0f;
        break;
    case 8: m.roughness = 0.05f; m.coat = 1.0f; m.coatRoughness = 0.02f; m.specular = 1.2f; break;
    case 9: m.roughness = 0.85f; m.specular = 0.2f; m.sheen = 1.0f; m.sheenRoughness = 0.3f; break;
    case 10: m.roughness = 0.08f; m.specular = 1.0f; m.thinFilm = 1.0f; m.thinFilmThickness = 450.0f; m.thinFilmIOR = 1.33f; break;
    case 11: m.metallic = 1.0f; m.roughness = 0.25f; m.thinFilm = 0.8f; m.thinFilmThickness = 300.0f; m.thinFilmIOR = 1.8f; break;
    case 12: m.transmission = 1.0f; m.ior = 1.5f; m.roughness = 0.04f; m.specular = 1.0f; m.baseColor[0] = m.baseColor[1] = m.baseColor[2] = 1.0f; m.doubleSided = true; break;
    case 13: m.transmission = 1.0f; m.ior = 2.42f; m.dispersion = 0.6f; m.roughness = 0.03f; m.specular = 1.2f; m.baseColor[0] = m.baseColor[1] = m.baseColor[2] = 1.0f; m.doubleSided = true; break;
    case 14: m.transmission = 1.0f; m.ior = 1.33f; m.roughness = 0.05f; m.glassTint[0] = 0.85f; m.glassTint[1] = 0.95f; m.glassTint[2] = 1.0f; m.doubleSided = true; break;
    default: break;
    }
}
static uint64_t materialKey(Material& m, const RenderSettings& s, size_t textureCount) {
    std::vector<uint8_t> blob;
    std::vector<std::shared_ptr<const App::SnapData>> refs;
    Archive ar; ar.buf = &blob; ar.refs = &refs;
    visitMaterial(ar, m);
    uint64_t h = 1469598103934665603ull;
    for (uint8_t b : blob) h = (h ^ b) * 1099511628211ull;
    for (float g : { m.transmission, m.ior, m.dispersion, m.glassTint[0], m.glassTint[1], m.glassTint[2] }) { uint32_t u; std::memcpy(&u, &g, 4); h = (h ^ u) * 1099511628211ull; }
    const uint8_t* p = (const uint8_t*)&s.key;
    for (size_t i = 0; i < sizeof(LightSettings) * 3; i++) h = (h ^ p[i]) * 1099511628211ull;   // key, fill, rim
    float more[6] = { s.exposure, s.ambient, (float)s.mode, s.textures ? 1.0f : 0.0f, s.hdri ? s.hdriRotation : -1.0f, s.clay ? 1.0f : 0.0f };
    p = (const uint8_t*)more;
    for (size_t i = 0; i < sizeof(more); i++) h = (h ^ p[i]) * 1099511628211ull;
    return h ^ (textureCount * 0x9E3779B97F4A7C15ull);
}

// ---------------------------------------------------------------------------
// Outliner + Details
// ---------------------------------------------------------------------------
static int g_selJoint = -1;

// Details > Follow a joint: parent a prop to a joint over time, with keys
static void attachPanel(App& app, int mi) {
    Scene& sc = app.scene;
    Mesh& m = sc.meshes[mi];
    subHeading("Follow a joint");
    const int f = frameOf(app, app.time);
    const int active = m.attachKeys.empty() ? -1 : m.attachKeys[attachKeyIndex(m, f)].node;
    auto nodeName = [&](int node) -> std::string {
        if (node < 0) return "Nothing (stays in the world)";
        for (const Joint& j : sc.joints) if (j.node == node) return j.owner > 0 ? j.name + "  (character " + std::to_string(j.owner + 1) + ")" : j.name;
        return node < (int)sc.nodeNames.size() ? sc.nodeNames[node] : std::string("?");
    };
    auto setParent = [&](int node) {   // from this frame on, keeping it where it is right now
        if (m.attachKeys.empty()) { Mesh::AttachKey k; k.frame = f; k.node = -1; k.offset = m.userXform; m.attachKeys.push_back(k); }
        Mesh::AttachKey& k = attachKeyAt(m, f);
        k.node = node;
        k.offset = inverse(attachParent(app.nodeWorld, node)) * m.userXform;
        m.attachValid = false;
    };
    leftLabel("Joint");
    static char filter[64] = "";
    if (ImGui::BeginCombo("##attachjoint", nodeName(active).c_str(), ImGuiComboFlags_HeightLarge)) {
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##jf", "Filter, e.g. hand_r", filter, sizeof(filter));
        if (ImGui::Selectable("Nothing (stays in the world)", active < 0)) setParent(-1);
        std::string flt = filter;
        for (char& c : flt) c = (char)std::tolower((unsigned char)c);
        for (const Joint& j : sc.joints) {
            std::string n = j.name;
            for (char& c : n) c = (char)std::tolower((unsigned char)c);
            if (!flt.empty() && n.find(flt) == std::string::npos) continue;
            ImGui::PushID(j.node);
            if (ImGui::Selectable(nodeName(j.node).c_str(), active == j.node)) setParent(j.node);
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    g_labelPending = false;
    helpMarker("From this frame on, the object follows the joint (moves and turns with it), keeping where it is now.\n"
               "Pick Nothing at a later frame to let go of it (thrown, dropped). Move or rotate it by hand to\n"
               "set its offset: that's keyed at the current frame, and offsets blend between keys.");
    if (!g_sockets.empty()) {   // or a socket: the pivot goes right onto it
        leftLabel("Socket");
        if (ImGui::BeginCombo("##attachsocket", "Snap into a socket...")) {
            for (size_t si = 0; si < g_sockets.size(); si++) {
                const Socket& so = g_sockets[si];
                ImGui::PushID((int)si);
                if (ImGui::Selectable((std::string(so.name) + "   (" + nodeName(so.node) + ")").c_str())) {
                    attachToSocket(app, mi, (int)si, f);
                    showToast(app, std::string("In ") + so.name + " from this frame");
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        g_labelPending = false;
        helpMarker("Sockets are made in the Rigging workspace (Rig Builder > Sockets). The prop's pivot\nsnaps onto the socket and follows it from this frame; pick Nothing above later to let go.");
    }
    if (!m.attachKeys.empty()) {
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::SmallButton("Key here")) { attachKeyAt(m, f); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Hold the current offset from this frame (so later changes blend from here).");
        ImGui::SameLine();
        if (active >= 0 && ImGui::SmallButton("Snap onto joint")) {
            Mesh::AttachKey& k = attachKeyAt(m, f);
            Vec3 piv = m.pivot + m.pivotOffset;
            k.offset = translation(piv * -1.0f);   // its pivot exactly on the joint, joint's axes
            m.attachValid = false;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Put its pivot right on the joint. Then rotate / move it into the grip.");
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear")) { m.attachKeys.clear(); m.attachValid = false; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove all keys: it stays where it is now.");
        // the keys
        int del = -1;
        for (int i = 0; i < (int)m.attachKeys.size(); i++) {
            const Mesh::AttachKey& k = m.attachKeys[i];
            ImGui::PushID(i);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
            bool here = k.frame == f;
            char lab[160];
            snprintf(lab, sizeof(lab), "%s frame %d: %s", here ? ">" : " ", k.frame, nodeName(k.node).c_str());
            if (ImGui::Selectable(lab, here, 0, ImVec2(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - 4, 0))) { app.time = k.frame / app.scene.fps; app.playing = false; app.timeJumped = true; }
            ImGui::SameLine();
            if (m.attachKeys.size() > 1 && ImGui::SmallButton("x")) del = i;
            ImGui::PopID();
        }
        if (del >= 0) { m.attachKeys.erase(m.attachKeys.begin() + del); m.attachValid = false; }
    }
}

static const char* selectionName(const App& app) {
    static std::string n;
    switch (app.selKind) {
    case App::SelCharacter: n = app.scene.displayName.empty() ? std::string("Character") : app.scene.displayName; return n.c_str();
    case App::SelExtra: n = app.scene.extras[app.selIndex].name; return n.c_str();
    case App::SelMesh: n = app.scene.meshes[app.selIndex].name; return n.c_str();
    case App::SelSnapshot: n = app.snapshots[app.selIndex].name; return n.c_str();
    case App::SelCollider: n = app.colliders[app.selIndex].name; return n.c_str();
    case App::SelLight: n = app.settings.lights[app.selIndex].name; return n.c_str();
    case App::SelStudioLight: return app.selIndex == 0 ? "Key light" : app.selIndex == 1 ? "Fill light" : "Rim light";
    case App::SelCamera: n = app.userCameras[app.selIndex].name; return n.c_str();
    case App::SelClip: n = app.scene.clips[app.selIndex].name; return n.c_str();
    case App::SelGroup: n = app.groups[app.selIndex].name; return n.c_str();
    default: return "Nothing";
    }
}

static void selectItem(App& app, App::SelKind k, int i) {
    if (k != App::SelNone && (k != app.selKind || i != app.selIndex)) app.flashTime = ImGui::GetTime();
    app.selKind = k; app.selIndex = i;
    if (k == App::SelMesh && i >= 0 && i < (int)app.scene.meshes.size() && !app.scene.meshes[i].parts.empty())
        app.selMaterial = app.scene.meshes[i].parts[0].material;
}

static void playClip(App& app, int i) {
    app.scene.selectClip(i);
    app.timeJumped = true;
    app.time = app.scene.timeBegin();
    app.exportStart = frameOf(app, app.scene.timeBegin());
    app.exportEnd = frameOf(app, app.scene.timeEnd());
    app.playing = true;
}

static void makeMeshCloth(App& app, int mi) {
    // Paint the mesh automatically: white (simulated) at the bottom, black (pinned) along the top,
    // like a cape or skirt. Then it uses the normal painted-cloth path.
    Mesh& m = app.scene.meshes[mi];
    if (m.vertices.empty()) return;
    float y0 = 1e30f, y1 = -1e30f;
    for (const Vertex& v : m.vertices) { y0 = std::min(y0, v.pos[1]); y1 = std::max(y1, v.pos[1]); }
    int sets = (int)m.colorSetNames.size();
    std::vector<float> colors((size_t)m.vertices.size() * (sets + 1) * 4);
    for (size_t v = 0; v < m.vertices.size(); v++) {
        for (int k = 0; k < sets * 4; k++) colors[v * (sets + 1) * 4 + k] = m.colors[v * sets * 4 + k];
        float t = (y1 - m.vertices[v].pos[1]) / std::max(y1 - y0, 1e-6f);   // 0 at the top
        float w = std::clamp((t - 0.08f) / 0.4f, 0.0f, 1.0f);
        for (int k = 0; k < 3; k++) colors[v * (sets + 1) * 4 + sets * 4 + k] = w;
        colors[v * (sets + 1) * 4 + sets * 4 + 3] = 1.0f;
    }
    m.colors.swap(colors);
    m.colorSetNames.push_back("cloth (auto)");
    if (!m.baseColors.empty() || !m.baseVertices.empty()) { m.baseColors.clear(); m.baseVertices.clear(); m.subdivLevel = m.subdivApplied = 0; }
    app.physics.setup(app.scene);
    if (mi < (int)app.physics.clothMeshes.size()) {
        app.physics.clothMeshes[mi].enabled = true;
        app.physics.clothMeshes[mi].colorSet = (int)m.colorSetNames.size() - 1;
        app.physics.clothMeshes[mi].maxDistance = std::max(0.5f, (y1 - y0));
    }
    app.physics.settings.enabled = true;
    app.physics.markDirty();
    app.timeJumped = true;
}

static void addMenuItems(App& app) {
    // Everything you can put in the scene, by kind
    if (ImGui::BeginMenu("Character")) {
        if (ImGui::MenuItem("Import FBX / OBJ...")) importDialog(app);
        if (ImGui::MenuItem("Add another character (FBX)...")) { std::string p = openFileDialog(app.hwnd); if (!p.empty()) addCharacter(app, p); }
        if (ImGui::MenuItem("Add object / prop (FBX / OBJ)...")) importPropDialog(app);
        ImGui::Separator();
        if (ImGui::MenuItem("Demo: material spheres")) loadDemo(app, false);
        if (ImGui::MenuItem("Demo: cloth on a ball")) loadDemo(app, true);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Shape")) {
        for (const prim::Entry& e : prim::kShapes) {
            if (ImGui::MenuItem(e.label)) addBuiltin(app, e.id);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", e.tip);
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Prop")) {
        for (const prim::Entry& e : prim::kProps) {
            if (ImGui::MenuItem(e.label)) addBuiltin(app, e.id);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", e.tip);
        }
        ImGui::Separator();
        ImGui::TextDisabled("Placeholders - real assets coming.");
        if (ImGui::MenuItem("Your own (FBX / OBJ)...")) importPropDialog(app);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Animation")) {
        if (ImGui::MenuItem("Import onto skeleton...")) importAnimationDialog(app);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Camera")) {
        if (ImGui::MenuItem("From current view")) addCameraFromView(app);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Clothing")) {
        bool meshSel = app.selKind == App::SelMesh;
        if (ImGui::MenuItem("Make selected mesh cloth", nullptr, false, meshSel)) makeMeshCloth(app, app.selIndex);
        if (ImGui::MenuItem("Paint cloth weights on selected mesh", nullptr, false, meshSel)) startPaint(app, app.selIndex);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Simulates the selected mesh as cloth: pinned along its top, free at the bottom\n(paint a 'cloth' colour set in Maya for full control).");
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Light")) {
        if (ImGui::MenuItem("Point")) addLight(app, LightOmni);
        if (ImGui::MenuItem("Spot")) addLight(app, LightSpot);
        if (ImGui::MenuItem("Sun (directional)")) addLight(app, LightDirectional);
        if (ImGui::MenuItem("Area (soft panel)")) addLight(app, LightArea);
        ImGui::Separator();
        if (ImGui::MenuItem("Sky (gradient)", nullptr, !app.settings.hdri)) app.settings.hdri = false;
        if (ImGui::MenuItem("Sky (HDRI image)...")) hdriDialog(app);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Collider")) {
        if (ImGui::MenuItem("Sphere")) addCollider(app, 0);
        if (ImGui::MenuItem("Capsule")) addCollider(app, 1);
        ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Snapshot of this pose", "Shift+S")) takeSnapshot(app);
}

// One outliner row: icon + name, with optional eye / lock toggles on the right.
struct ClipPayload { const Scene* scene; int clip; };   // drag a clip (Outliner, Sequencer palette)
// Set just before an outlinerRow call: the row becomes a drag source and / or a drop target (reset after the row).
static const char* g_rowDragType = nullptr; static const void* g_rowDragData = nullptr; static size_t g_rowDragSize = 0;
static const char* g_rowDropType = nullptr; static std::vector<uint8_t> g_rowDropped;
static bool outlinerRow(const char* id, int icon, const char* label, bool selected, float indent, bool* visible = nullptr, bool* locked = nullptr,
                        const char* tip = nullptr, bool* rightClicked = nullptr) {
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const float h = ImGui::GetTextLineHeight() + 4 * dpi;
    const float iconSz = h - 4 * dpi;
    ImGui::PushID(id);
    ImVec2 p = ImGui::GetCursorPos();
    float right = ImGui::GetContentRegionAvail().x;
    float togglesW = ((visible ? 1 : 0) + (locked ? 1 : 0)) * (iconSz + 6 * dpi);
    bool clicked = ImGui::Selectable("##row", selected, ImGuiSelectableFlags_AllowOverlap | ImGuiSelectableFlags_AllowDoubleClick,
                                     ImVec2(std::max(10.0f, right - togglesW), h));
    if (tip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", tip);
    if (rightClicked) *rightClicked = ImGui::IsItemClicked(ImGuiMouseButton_Right);
    if (g_rowDragType && ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload(g_rowDragType, g_rowDragData, g_rowDragSize);
        ImGui::TextUnformatted(label);
        ImGui::EndDragDropSource();
    }
    g_rowDropped.clear();
    if (g_rowDropType && ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload(g_rowDropType)) g_rowDropped.assign((const uint8_t*)pl->Data, (const uint8_t*)pl->Data + pl->DataSize);
        ImGui::EndDragDropTarget();
    }
    g_rowDragType = nullptr; g_rowDropType = nullptr;
    ImGui::SetCursorPos(ImVec2(p.x + indent, p.y + 2 * dpi));
    iconImage(icon, iconSz);
    ImGui::SameLine(0, 6 * dpi);
    ImGui::SetCursorPosY(p.y + (h - ImGui::GetTextLineHeight()) * 0.5f);
    if (visible && !*visible) ImGui::TextDisabled("%s", label); else ImGui::TextUnformatted(label);
    float x = p.x + right - togglesW;
    if (visible) {
        ImGui::SetCursorPos(ImVec2(x, p.y));
        if (iconButton("##vis", *visible ? Icon_eye : Icon_eye_off, false, *visible ? "Hide (H)|Hides it in the viewport and renders. Shift+H shows everything again." : "Show|It's hidden. Click to show it again.", iconSz - 6 * dpi)) *visible = !*visible;
        x += iconSz + 6 * dpi;
    }
    if (locked) {
        ImGui::SetCursorPos(ImVec2(x, p.y));
        if (iconButton("##lock", *locked ? Icon_lock : Icon_unlock, false, *locked ? "Unlock|Locked: it can't be clicked or moved in the viewport. Click to unlock." : "Lock|Stops it being clicked or moved in the viewport, so you can work around it.", iconSz - 6 * dpi)) *locked = !*locked;
    }
    ImGui::SetCursorPos(p);                 // finish the row with a real item so the list grows
    ImGui::Dummy(ImVec2(1.0f, h));
    ImGui::PopID();
    return clicked;
}

// A category header that folds its rows (rows stay flush left, no tree indent).
static bool outlinerCategory(const char* name, int icon, int count) {
    static std::map<std::string, bool> open;
    auto it = open.find(name);
    if (it == open.end()) it = open.emplace(name, true).first;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const float h = ImGui::GetTextLineHeight() + 6 * dpi;
    ImGui::PushID(name);
    ImVec2 p = ImGui::GetCursorPos();
    ImGui::PushStyleColor(ImGuiCol_Header, kSectionHeader);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, kSectionHeaderHover);
    bool clicked = ImGui::Selectable("##cat", true, ImGuiSelectableFlags_None, ImVec2(0, h));
    ImGui::PopStyleColor(2);
    ImGui::SetCursorPos(ImVec2(p.x + 4 * dpi, p.y + 3 * dpi));
    ImGui::TextDisabled("%s", it->second ? "v" : ">");
    ImGui::SameLine(0, 6 * dpi);
    ImGui::SetCursorPosY(p.y + 2 * dpi);
    iconImage(icon, h - 4 * dpi);
    ImGui::SameLine(0, 6 * dpi);
    ImGui::SetCursorPosY(p.y + 3 * dpi);
    if (g_fontBold) ImGui::PushFont(g_fontBold, 0.0f);
    ImGui::Text("%s", name);
    if (g_fontBold) ImGui::PopFont();
    if (count >= 0) { ImGui::SameLine(); ImGui::TextDisabled("%d", count); }
    ImGui::SetCursorPos(p);                 // finish the row with a real item so the list grows
    ImGui::Dummy(ImVec2(1.0f, h));
    ImGui::PopID();
    if (clicked) it->second = !it->second;
    return it->second;
}

static void transformFields(App& app) {
    Mat4* xform = nullptr;
    Mat4 anchor;
    if (!selectionMatrices(app, xform, anchor)) return;
    float m[16], t[3], r[3], sc[3];
    if (app.selKind == App::SelStudioLight) return;   // aimed with Direction / Height below (or the gizmo)
    if (app.selKind == App::SelLight && app.settings.lights[app.selIndex].type == LightDirectional) return;
    toGL(*xform * anchor, m);
    ImGuizmo::DecomposeMatrixToComponents(m, t, r, sc);
    bool changed = false;
    changed |= lDragFloat3("Position", t, 0.01f, 0, 0, "%.3f");
    if (app.selKind != App::SelLight) {
        changed |= lDragFloat3("Rotation", r, 0.5f, 0, 0, "%.1f");
        changed |= lDragFloat3("Scale", sc, 0.01f, 0.001f, 1000.0f, "%.3f");
    }
    if (changed) {
        ImGuizmo::RecomposeMatrixFromComponents(t, r, sc, m);
        Mat4 before = *xform;
        *xform = fromGL(m) * inverse(anchor);
        if (app.selKind == App::SelGroup) applyGroupDelta(app, *xform * inverse(before));
        if (app.selKind == App::SelLight || app.selKind == App::SelStudioLight) lightFromGizmo(app);
    }
    if (app.selKind != App::SelLight && app.selKind != App::SelGroup) {
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::SmallButton("Reset transform")) *xform = Mat4::identity();
    }
}

static void pivotFields(App& app) {
    if (app.selKind != App::SelMesh && app.selKind != App::SelCharacter && app.selKind != App::SelSnapshot) return;
    leftLabel("Pivot");
    if (ImGui::Checkbox("Edit (hold D)", &app.pivotMode)) {}
    ImGui::SameLine();
    if (ImGui::SmallButton("Reset##pivot")) {
        if (app.selKind == App::SelMesh) app.scene.meshes[app.selIndex].pivotOffset = Vec3(0, 0, 0);
        else if (app.selKind == App::SelCharacter) {
            Vec3 bmin, bmax;
            app.scene.computeBounds(app.nodeWorld, bmin, bmax);
            Vec3 c = inverse(app.modelXform).transformPoint((bmin + bmax) * 0.5f);
            app.turntablePivot = Vec3(c.x, app.scene.groundHeight, c.z);
        } else {
            App::Snapshot& sn = app.snapshots[app.selIndex];
            sn.center = (sn.bmin + sn.bmax) * 0.5f; sn.center.y = sn.bmin.y;
        }
    }
    helpMarker("Like Maya's D key: while editing, the gizmo moves the pivot (where the object rotates and scales from) instead of the object.\n"
               "Reset puts it back in the centre (the character's goes to its feet).");
}

static void detailsPanel(App& app) {
    Scene& sc = app.scene;
    if (g_fontBold) ImGui::PushFont(g_fontBold, 0.0f);
    ImGui::TextUnformatted(selectionName(app));
    if (g_fontBold) ImGui::PopFont();
    switch (app.selKind) {
    case App::SelNone:
        ImGui::TextDisabled("Click something in the viewport or the list above.");
        break;
    case App::SelCharacter: {
        transformFields(app);
        pivotFields(app);
        int level = 0;
        for (const Mesh& m : sc.meshes) level = std::max(level, m.subdivLevel);
        if (lSliderInt("Subdivision (all)", &level, 0, 2)) for (Mesh& m : sc.meshes) m.subdivLevel = level;
        helpMarker("Smooths every mesh (Loop subdivision), like Maya's smooth preview. Each level is 4x the triangles.");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::SmallButton("Show all meshes")) for (Mesh& m : sc.meshes) m.visible = true;
        break;
    }
    case App::SelExtra: {
        Scene::ExtraChar& e = sc.extras[app.selIndex];
        transformFields(app);
        Scene& sub = *e.scene;
        subHeading("Animation");
        if (!sub.clips.empty()) {
            leftLabel("Clip");
            if (ImGui::BeginCombo("##xclip", sub.currentClip >= 0 ? sub.clips[sub.currentClip].name.c_str() : "(still)")) {
                if (ImGui::Selectable("(still)", sub.currentClip < 0)) sc.selectExtraClip(app.selIndex, -1);
                for (int i = 0; i < (int)sub.clips.size(); i++)
                    if (ImGui::Selectable(sub.clips[i].name.c_str(), sub.currentClip == i)) { sc.selectExtraClip(app.selIndex, i); app.timeJumped = true; }
                ImGui::EndCombo();
            }
            g_labelPending = false;
            helpMarker("Plays on the same timeline as the first character, looping if it's shorter.");
        } else ImGui::TextDisabled("No animation in this file.");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::SmallButton("Import animation onto this character...")) importAnimationForDialog(app, app.selIndex);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Play another FBX's animation (e.g. from Mixamo) on this character's skeleton.");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::SmallButton("Remove from the scene")) deleteSelectedOne(app);
        break;
    }
    case App::SelMesh: {
        Mesh& m = sc.meshes[app.selIndex];
        lCheckbox("Visible", &m.visible);
        lCheckbox("Locked", &m.locked);
        helpMarker("Locked meshes can't be clicked in the viewport (handy for floors and backgrounds).");
        subHeading("Transform");
        transformFields(app);
        pivotFields(app);
        if (!m.skinned && !sc.joints.empty()) attachPanel(app, app.selIndex);
        subHeading("Mesh settings");
        lSliderInt("Subdivision", &m.subdivLevel, 0, 2);
        {
            const char* modes[] = { "Catmull-Clark", "PN triangles", "Flat" };
            lCombo("Smoothing", &m.subdivMode, modes, 3);
            const char* om[] = { "Like the rest", "None", "Its own" };
            lCombo("Outline", &m.outlineMode, om, 3);
            helpMarker("This object's ink line (Visuals > Outlines): the same as everything else, none, or its own colour and width.");
            if (m.outlineMode == 2) {
                lColor3("Line colour", m.outlineColor);
                lSliderFloat("Line width", &m.outlineWidth, 0.0f, 4.0f, "%.2fx");
            }
            if (m.autoUVs) ImGui::TextDisabled("No UVs in the file: Stager made cylindrical ones.");
        }
        helpMarker("Smooth preview, like Maya's 2 / 3 keys or Marmoset's subdivision. Each level is 4x the triangles.");
        lCheckbox("Show back faces", &m.twoSided);
        helpMarker("Draw this mesh from both sides (open meshes, planes, single-sided cloth) even with backface culling on.");
        lCheckbox("Backface culling (scene)", &app.settings.backfaceCulling);
        helpMarker("Hide the back of faces for every mesh (faster). Materials set to Double sided and meshes with\nShow back faces are always drawn from both sides.");
        leftLabel("Triangles");
        ImGui::Text("%zu%s", m.indices.size() / 3, m.skinned ? "  (skinned)" : "");
        subHeading("Materials");
        for (size_t pi = 0; pi < m.parts.size(); pi++) {
            ImGui::PushID((int)pi);
            char label[32];
            snprintf(label, sizeof(label), "Slot %zu", pi + 1);
            leftLabel(label);
            if (ImGui::Selectable(sc.materials[m.parts[pi].material].name.c_str(), app.selMaterial == m.parts[pi].material)) {
                app.selMaterial = m.parts[pi].material;
                ImGui::SetWindowFocus("###materials");
            }
            g_labelPending = false;
            ImGui::PopID();
        }
        if (!m.colorSetNames.empty() || app.physics.clothVertices(app.selIndex)) {
            subHeading("Cloth");
            if (app.selIndex < (int)app.physics.clothMeshes.size()) {
                ClothMeshSettings& cs = app.physics.clothMeshes[app.selIndex];
                if (lCheckbox("Simulate as cloth", &cs.enabled)) app.physics.markDirty();
                if (cs.enabled && lSliderFloat("Max distance", &cs.maxDistance, 0.01f, 5.0f, "%.2f m")) app.physics.markDirty();
            }
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
            if (ImGui::SmallButton(app.paint.active ? "Painting... (Done)" : "Paint cloth weights")) { if (app.paint.active) endPaint(app); else startPaint(app, app.selIndex); }
            helpMarker("Paint which parts simulate, right in the viewport: white = moves with physics, black = stays on the skin.");
        } else {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
            if (ImGui::SmallButton("Make cloth")) makeMeshCloth(app, app.selIndex);
            helpMarker("Simulates this mesh as cloth, pinned along its top. Then paint it, or paint a 'cloth' colour set in Maya.");
            ImGui::SameLine();
            if (ImGui::SmallButton("Paint cloth weights")) startPaint(app, app.selIndex);
            helpMarker("Start from nothing simulated and paint the parts that should move (white).");
        }
        break;
    }
    case App::SelSnapshot: {
        App::Snapshot& sn = app.snapshots[app.selIndex];
        lCheckbox("Visible", &sn.visible);
        transformFields(app);
        pivotFields(app);
        break;
    }
    case App::SelCollider: {
        App::Collider& c = app.colliders[app.selIndex];
        if (c.linkedMesh >= 0) {
            ImGui::TextWrapped("Follows the mesh \"%s\" - select that mesh to move it.", sc.meshes[c.linkedMesh].name.c_str());
            lSliderFloat("Radius", &c.radius, 0.01f, 5.0f, "%.3f");
            lCheckbox("Enabled", &c.enabled);
            break;
        }
        transformFields(app);
        const char* shapes[] = { "Sphere", "Capsule" };
        lCombo("Shape", &c.shape, shapes, 2);
        lSliderFloat("Radius", &c.radius, 0.01f, 5.0f, "%.3f");
        if (c.shape == 1) lSliderFloat("Half length", &c.halfLength, 0.0f, 5.0f, "%.3f");
        lCheckbox("Enabled", &c.enabled);
        helpMarker("Cloth and hair collide with enabled colliders. Move it with the gizmo while the simulation runs.");
        break;
    }
    case App::SelLight: {
        ExtraLight& l = app.settings.lights[app.selIndex];
        lInputText("Name", l.name, sizeof(l.name));
        const char* types[] = { "Sun (directional)", "Spot", "Point", "Area (soft panel)" };
        if (lCombo("Type", &l.type, types, 4) && l.type == LightArea && l.radius < 0.1f) l.radius = 0.5f;
        helpMarker("Sun: parallel light from far away. Spot: a cone. Point: a bulb shining every way.\nArea: a soft panel (like a softbox) shining one way - its Size makes the light and shadows softer.");
        lCheckbox("On", &l.enabled);
        lCheckbox("Follow the model", &l.follow);
        helpMarker("This light turns with the character even when the other lights stay fixed.");
        lColor3("Colour", l.color);
        lSliderFloat("Intensity", &l.intensity, 0.0f, l.type == LightDirectional ? 10.0f : 200.0f, "%.2f");
        helpMarker(l.type == LightDirectional ? "Brightness, like the key light." : "Brightness at 1 m. It falls off with distance like a real bulb.");
        if (l.type != LightDirectional) {
            transformFields(app);
            lSliderFloat("Range", &l.range, 0.1f, 100.0f, "%.1f m");
            helpMarker("The light fades to nothing by this distance.");
            lSliderFloat("Size", &l.radius, 0.0f, 5.0f, "%.2f m");
            helpMarker("Size of the bulb. Bigger = softer shadows and highlights (ray traced).");
        } else {
            lSliderFloat("Softness", &l.radius, 0.0f, 60.0f, "%.1f deg");
            helpMarker("Angular size of the light. Bigger = softer shadows (ray traced).");
        }
        if (l.type == LightSpot) {
            lSliderFloat("Cone angle", &l.spotAngle, 5.0f, 170.0f, "%.0f deg");
            lSliderFloat("Cone softness", &l.spotBlend, 0.0f, 1.0f);
        }
        if (l.type != LightOmni) {
            lSliderFloat("Rotation", &l.yaw, -180.0f, 180.0f, "%.0f deg");
            lSliderFloat("Tilt", &l.pitch, -89.0f, 89.0f, "%.0f deg");
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
            if (ImGui::SmallButton("Aim at character")) aimLight(app, l);
        }
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::SmallButton("Delete light")) deleteLight(app, app.selIndex);
        ImGui::TextDisabled("Real time: no shadows from added lights. Ray traced: full shadows.");
        break;
    }
    case App::SelStudioLight: {
        LightSettings* ls[3] = { &app.settings.key, &app.settings.fill, &app.settings.rim };
        const char* tips[3] = { "The main light and the only one with real-time shadows.", "Softer light that lifts the dark side.", "Light from behind that outlines the silhouette." };
        lCheckbox("On", &ls[app.selIndex]->enabled);
        lCheckbox("Follow the model", &ls[app.selIndex]->follow);
        helpMarker("This light turns with the character (turntable, rotating it) even when the other lights stay fixed.\n"
                   "To make every light follow, use Lighting > Lights move > Follow the model.");
        lightUI(selectionName(app), tips[app.selIndex], *ls[app.selIndex]);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::SmallButton("Reset to preset")) resetStudioLight(app, app.selIndex);
        helpMarker("Puts this light back to the values of the look preset you last applied (Lights > Presets).");
        break;
    }
    case App::SelCamera: {
        App::UserCamera& c = app.userCameras[app.selIndex];
        char buf[64];
        snprintf(buf, sizeof(buf), "%s", c.name.c_str());
        if (lInputText("Name", buf, sizeof(buf))) c.name = buf;
        lSliderFloat("Lens", &c.orbit.focalLength, 12.0f, 200.0f, "%.0f mm");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::SmallButton("Look through")) { setActiveOrbit(app); app.orbit = c.orbit; }
        ImGui::SameLine();
        if (ImGui::SmallButton("Set to current view")) c.orbit = app.orbit;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::SmallButton("Delete camera")) { deleteSelected(app); }
        break;
    }
    case App::SelGroup: {
        // Attributes all the members share: change one value, every member follows.
        App::Group& g = app.groups[app.selIndex];
        char buf[64];
        snprintf(buf, sizeof(buf), "%s", g.name.c_str());
        if (lInputText("Name", buf, sizeof(buf))) g.name = buf;
        leftLabel("Items");
        ImGui::Text("%zu", g.members.size());
        if (g.members.empty()) break;
        transformFields(app);
        if (g.kind == App::GroupMeshes) {
            int first = g.members[0];
            bool vis = sc.meshes[first].visible, lock = sc.meshes[first].locked;
            int level = sc.meshes[first].subdivLevel;
            if (lCheckbox("Visible", &vis)) for (int m : g.members) sc.meshes[m].visible = vis;
            if (lCheckbox("Locked", &lock)) for (int m : g.members) sc.meshes[m].locked = lock;
            if (lSliderInt("Subdivision", &level, 0, 2)) for (int m : g.members) sc.meshes[m].subdivLevel = level;
            leftLabel("Material");
            if (ImGui::BeginCombo("##grpmat", "Set for all...")) {
                for (int mi = 0; mi < (int)sc.materials.size(); mi++) {
                    ImGui::PushID(mi);
                    if (ImGui::Selectable(sc.materials[mi].name.c_str())) for (int m : g.members) for (MeshPart& p : sc.meshes[m].parts) p.material = mi;
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            g_labelPending = false;
        } else if (g.kind == App::GroupLights) {
            ExtraLight& f = app.settings.lights[g.members[0]];
            bool on = f.enabled;
            if (lCheckbox("On", &on)) for (int m : g.members) app.settings.lights[m].enabled = on;
            float inten = f.intensity;
            if (lSliderFloat("Intensity", &inten, 0.0f, 200.0f, "%.2f")) {
                float old = f.intensity;
                for (int m : g.members) {
                    ExtraLight& l = app.settings.lights[m];
                    l.intensity = old > 1e-6f ? l.intensity * (inten / old) : inten;   // keeps their balance
                }
            }
            helpMarker("Scales every light in the group, keeping how bright they are relative to each other.");
            float col[3] = { f.color[0], f.color[1], f.color[2] };
            if (lColor3("Colour", col)) for (int m : g.members) std::memcpy(app.settings.lights[m].color, col, sizeof(col));
            float size = f.radius;
            if (lSliderFloat("Size / softness", &size, 0.0f, 5.0f)) for (int m : g.members) app.settings.lights[m].radius = size;
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
            if (ImGui::SmallButton("Aim all at character")) for (int m : g.members) aimLight(app, app.settings.lights[m]);
        } else if (g.kind == App::GroupColliders) {
            bool on = app.colliders[g.members[0]].enabled;
            if (lCheckbox("Enabled", &on)) for (int m : g.members) app.colliders[m].enabled = on;
            float r = app.colliders[g.members[0]].radius;
            if (lSliderFloat("Radius", &r, 0.01f, 5.0f, "%.3f")) for (int m : g.members) app.colliders[m].radius = r;
        } else if (g.kind == App::GroupSnapshots) {
            bool vis = app.snapshots[g.members[0]].visible;
            if (lCheckbox("Visible", &vis)) for (int m : g.members) app.snapshots[m].visible = vis;
        } else if (g.kind == App::GroupCameras) {
            float lens = app.userCameras[g.members[0]].orbit.focalLength;
            if (lSliderFloat("Lens", &lens, 12.0f, 200.0f, "%.0f mm")) for (int m : g.members) app.userCameras[m].orbit.focalLength = lens;
        }
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::SmallButton("Ungroup")) { app.groups.erase(app.groups.begin() + app.selIndex); app.selKind = App::SelNone; app.selIndex = -1; }
        break;
    }
    case App::SelClip: {
        const AnimClip& c = sc.clips[app.selIndex];
        leftLabel("Length");
        ImGui::Text("%.2f s  (%d frames)", c.timeEnd - c.timeBegin, (int)std::lround((c.timeEnd - c.timeBegin) * (c.fps > 0 ? c.fps : sc.fps)));
        leftLabel("Source");
        ImGui::TextUnformatted(c.external >= 0 ? "Imported onto this skeleton" : "From the character file");
        if (c.external >= 0 && !app.retargetReport.empty()) { leftLabel("Joints"); ImGui::TextWrapped("%s", app.retargetReport.c_str()); }
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::SmallButton("Play")) playClip(app, app.selIndex);
        ImGui::SameLine();
        if (ImGui::SmallButton("Add to sequence")) {
            sc.updateSequence(); Scene::SeqItem it; it.clip = app.selIndex; it.blend = 0; it.start = sc.sequenceLength();
            sc.sequence.push_back(it); sc.sequenceOn = true; app.showSequencer = true; app.timeJumped = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Delete clip")) { deleteSelectedOne(app); break; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove this clip from the scene (Del). The file isn't touched.");
        break;
    }
    }
}

static bool inMulti(const App& app, int kind, int idx) {
    return app.multiKind == kind && std::find(app.multi.begin(), app.multi.end(), idx) != app.multi.end();
}
static int groupOf(const App& app, int kind, int idx) {
    for (int g = 0; g < (int)app.groups.size(); g++)
        if (app.groups[g].kind == kind && std::find(app.groups[g].members.begin(), app.groups[g].members.end(), idx) != app.groups[g].members.end()) return g;
    return -1;
}
// Click = select; Ctrl+click = add to / remove from the multi-selection (same kind only).
static void itemClicked(App& app, int kind, App::SelKind sk, int idx) {
    if (ImGui::GetIO().KeyShift && kind >= 0 && app.selKind == sk && app.selIndex >= 0) {
        // Shift + click: everything between the last clicked item and this one (like Maya's Outliner)
        int a = std::min(app.selIndex, idx), b = std::max(app.selIndex, idx);
        if (app.multiKind != kind) app.multi.clear();
        app.multiKind = kind;
        for (int i = a; i <= b; i++) {
            if (kind == App::GroupMeshes && i < (int)app.scene.meshes.size() && app.scene.meshes[i].deleted) continue;
            if (std::find(app.multi.begin(), app.multi.end(), i) == app.multi.end()) app.multi.push_back(i);
        }
        selectItem(app, sk, idx);
        return;
    }
    if (ImGui::GetIO().KeyCtrl && kind >= 0) {
        if (app.multiKind != kind) {
            app.multi.clear();
            app.multiKind = kind;
            if (app.selKind == sk && app.selIndex >= 0 && app.selIndex != idx) app.multi.push_back(app.selIndex);
        }
        auto it = std::find(app.multi.begin(), app.multi.end(), idx);
        if (it != app.multi.end()) app.multi.erase(it); else app.multi.push_back(idx);
    } else { app.multi.assign(1, idx); app.multiKind = kind; }
    selectItem(app, sk, idx);
}
static void moveToGroup(App& app, int kind, const std::vector<int>& items, int target) {
    for (App::Group& g : app.groups) {
        if (g.kind != kind) continue;
        for (int it : items) g.members.erase(std::remove(g.members.begin(), g.members.end(), it), g.members.end());
    }
    if (target >= 0) for (int it : items) app.groups[target].members.push_back(it);
}
static void newGroup(App& app, int kind, const std::vector<int>& items) {
    static const char* names[] = { "Meshes", "Lights", "Colliders", "Snapshots", "Cameras" };
    App::Group g;
    g.kind = kind;
    int n = 1;
    for (const App::Group& o : app.groups) if (o.kind == kind) n++;
    g.name = std::string(names[std::clamp(kind, 0, 4)]) + " group " + std::to_string(n);
    app.groups.push_back(g);
    moveToGroup(app, kind, items, (int)app.groups.size() - 1);
    selectItem(app, App::SelGroup, (int)app.groups.size() - 1);
    app.multi.clear();
}

static int g_ctxKind = -1, g_ctxIndex = -1, g_ctxGroup = -1;
static char g_renameBuf[64] = "";

// Right-click menu for an item or a group.
static void outlinerContextMenus(App& app) {
    if (ImGui::BeginPopup("##itemctx")) {
        std::vector<int> items;
        if (inMulti(app, g_ctxKind, g_ctxIndex) && app.multi.size() > 1) items = app.multi; else items.assign(1, g_ctxIndex);
        char label[96];
        snprintf(label, sizeof(label), items.size() > 1 ? "New group from %zu selected" : "New group", items.size());
        if (ImGui::MenuItem(label)) newGroup(app, g_ctxKind, items);
        for (int g = 0; g < (int)app.groups.size(); g++) {
            if (app.groups[g].kind != g_ctxKind) continue;
            ImGui::PushID(g);
            std::string t = "Move to \"" + app.groups[g].name + "\"";
            if (ImGui::MenuItem(t.c_str())) moveToGroup(app, g_ctxKind, items, g);
            ImGui::PopID();
        }
        if (groupOf(app, g_ctxKind, g_ctxIndex) >= 0 && ImGui::MenuItem("Remove from group")) moveToGroup(app, g_ctxKind, items, -1);
        if (g_ctxKind == App::GroupMeshes && g_ctxIndex >= 0 && g_ctxIndex < (int)app.scene.meshes.size()) {
            ImGui::Separator();
            bool isCloth = g_ctxIndex < (int)app.physics.clothMeshes.size() && app.physics.clothMeshes[g_ctxIndex].enabled;
            if (!isCloth && ImGui::MenuItem("Convert to cloth")) makeMeshCloth(app, g_ctxIndex);
            { bool mc = isMeshCollider(app, g_ctxIndex); if (!isCloth && ImGui::MenuItem("Cloth collider (this mesh's surface)", nullptr, mc)) setMeshCollider(app, g_ctxIndex, !mc); }
            if (ImGui::BeginMenu("Type")) {
                for (int r = 0; r < 5; r++) if (ImGui::MenuItem(kRoleNames[r], nullptr, app.scene.meshes[g_ctxIndex].role == r)) setMeshRole(app, g_ctxIndex, r);
                ImGui::EndMenu();
            }
            if (isCloth && ImGui::MenuItem("Stop simulating as cloth")) { app.physics.clothMeshes[g_ctxIndex].enabled = false; app.physics.markDirty(); }
            if (ImGui::MenuItem("Paint cloth weights")) startPaint(app, g_ctxIndex);
        }
        ImGui::Separator();
        {
            static const App::SelKind kindSel[5] = { App::SelMesh, App::SelLight, App::SelCollider, App::SelSnapshot, App::SelCamera };
            snprintf(label, sizeof(label), items.size() > 1 ? "Delete %zu selected" : "Delete", items.size());
            if (g_ctxKind >= 0 && g_ctxKind < 5 && ImGui::MenuItem(label, "Del")) {
                std::sort(items.rbegin(), items.rend());
                for (int i : items) deleteOne(app, kindSel[g_ctxKind], i);
                app.multi.clear();
                app.selKind = App::SelNone; app.selIndex = -1;
            }
        }
        ImGui::Separator();
        ImGui::TextDisabled("Tip: Ctrl+click to add to the selection, Shift+click for a range.");
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopup("##studioctx")) {
        if (LightSettings* sl = studioLight(app, g_ctxStudio)) {
            if (ImGui::MenuItem(sl->enabled ? "Turn off" : "Turn on")) sl->enabled = !sl->enabled;
            if (ImGui::MenuItem("Reset to the preset's values")) resetStudioLight(app, g_ctxStudio);
            if (ImGui::MenuItem("Delete", "Del")) { sl->removed = true; if (app.selKind == App::SelStudioLight && app.selIndex == g_ctxStudio) selectItem(app, App::SelNone, -1); }
        }
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopup("##groupctx")) {
        if (g_ctxGroup >= 0 && g_ctxGroup < (int)app.groups.size()) {
            App::Group& g = app.groups[g_ctxGroup];
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12);
            if (ImGui::InputText("##rename", g_renameBuf, sizeof(g_renameBuf), ImGuiInputTextFlags_EnterReturnsTrue)) { g.name = g_renameBuf; ImGui::CloseCurrentPopup(); }
            ImGui::SameLine();
            if (ImGui::SmallButton("Rename")) { g.name = g_renameBuf; ImGui::CloseCurrentPopup(); }
            if (ImGui::MenuItem("Ungroup (keep the items)")) {
                app.groups.erase(app.groups.begin() + g_ctxGroup);
                if (app.selKind == App::SelGroup) { app.selKind = App::SelNone; app.selIndex = -1; }
            }
        }
        ImGui::EndPopup();
    }
}

// Draws the groups of one kind (folders with their members) and then the ungrouped items.
// drawItem(index, indent) draws one row and returns true if it was right-clicked.
static void kindList(App& app, int kind, int count, const std::function<bool(int, float)>& drawItem) {
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    for (int g = 0; g < (int)app.groups.size(); g++) {
        App::Group& grp = app.groups[g];
        if (grp.kind != kind) continue;
        char id[24];
        snprintf(id, sizeof(id), "grp%d", g);
        std::string label = std::string(grp.open ? "v  " : ">  ") + grp.name + "  (" + std::to_string(grp.members.size()) + ")";
        bool rc = false;
        if (outlinerRow(id, Icon_folder, label.c_str(), app.selKind == App::SelGroup && app.selIndex == g, 0, nullptr, nullptr,
                        "Group: select it to move and edit all its items together. Double-click to fold. Right-click to rename / ungroup.", &rc)) {
            if (ImGui::IsMouseDoubleClicked(0)) grp.open = !grp.open;
            selectItem(app, App::SelGroup, g);
            app.multi.clear();
        }
        if (rc) { g_ctxGroup = g; snprintf(g_renameBuf, sizeof(g_renameBuf), "%s", grp.name.c_str()); ImGui::OpenPopup("##groupctx"); }
        if (grp.open)
            for (int m : grp.members)
                if (m >= 0 && m < count && drawItem(m, 14 * dpi)) { g_ctxKind = kind; g_ctxIndex = m; ImGui::OpenPopup("##itemctx"); }
    }
    for (int i = 0; i < count; i++) {
        if (groupOf(app, kind, i) >= 0) continue;
        if (drawItem(i, 0)) { g_ctxKind = kind; g_ctxIndex = i; ImGui::OpenPopup("##itemctx"); }
    }
}

static void outlinerWindow(App& app) {
    if (!app.showScene) return;
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 6.0f * ImGui::GetStyle().FontScaleDpi);   // a slim scrollbar: more room for names
    const bool olOpen = ImGui::Begin(IL(IC_LIST, "Outliner###outliner"), &app.showScene);
    if (!olOpen) { ImGui::End(); ImGui::PopStyleVar(); return; }
    struct PopSV { ~PopSV() { ImGui::PopStyleVar(); } } popSV;   // popped after the End below (destructors run last)
    Scene& sc = app.scene;
    const float dpi = ImGui::GetStyle().FontScaleDpi;

    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_SliderGrab]);
    if (ImGui::Button("+ Add", ImVec2(ImGui::GetFontSize() * 5, 0))) ImGui::OpenPopup("##addpopup");
    ImGui::PopStyleColor();
    if (ImGui::BeginPopup("##addpopup")) { addMenuItems(app); ImGui::EndPopup(); }
    ImGui::SameLine();
    if (app.multi.size() > 1) {
        if (ImGui::Button("Group selected")) newGroup(app, app.multiKind, app.multi);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Put the %zu Ctrl+clicked items in a group (Ctrl+G)", app.multi.size());
    } else ImGui::TextDisabled("%s", sc.displayName.c_str());

    float treeH = std::max(140.0f * dpi, ImGui::GetContentRegionAvail().y * 0.5f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kSectionBody);
    ImGui::BeginChild("##tree", ImVec2(0, treeH), ImGuiChildFlags_ResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4 * dpi, 1 * dpi));

    if (!sc.meshes.empty() || !sc.joints.empty()) {
        if (outlinerCategory("Character", Icon_character, -1)) {
            std::string charLabel = sc.displayName.empty() ? std::string("Whole character") : sc.displayName;
            if (outlinerRow("char", Icon_character, charLabel.c_str(), app.selKind == App::SelCharacter, 0, nullptr, nullptr, "The whole imported file: move, rotate and scale everything together"))
                selectItem(app, App::SelCharacter, -1);
            kindList(app, App::GroupMeshes, (int)sc.meshes.size(), [&](int i, float indent) {
                Mesh& m = sc.meshes[i];
                if (m.deleted || m.prop || m.owner > 0) return false;   // objects / props / added characters have their own lists
                bool cloth = app.physics.clothVertices(i) != nullptr;
                char id[32];
                snprintf(id, sizeof(id), "m%d", i);
                std::string label = m.name + (m.subdivLevel > 0 ? "  (smooth " + std::to_string(m.subdivLevel) + ")" : std::string());
                bool rc = false;
                bool sel = (app.selKind == App::SelMesh && app.selIndex == i) || inMulti(app, App::GroupMeshes, i);
                g_rowDropType = "STAGER_MAT";
                if (outlinerRow(id, cloth ? Icon_cloth : Icon_mesh, label.c_str(), sel, 10 * dpi + indent, &m.visible, &m.locked, nullptr, &rc))
                    itemClicked(app, App::GroupMeshes, App::SelMesh, i);
                if (g_rowDropped.size() == sizeof(int)) { int mat; std::memcpy(&mat, g_rowDropped.data(), sizeof(int)); if (mat >= 0 && mat < (int)app.scene.materials.size()) assignDroppedMaterial(app, (int)i, mat, -1); }
                return rc;
            });
            if (!sc.joints.empty()) {
                static bool showJoints = false;
                char label[64];
                size_t mainJ = 0;
                for (const Joint& jj : sc.joints) if (jj.owner == 0) mainJ++;
                snprintf(label, sizeof(label), "Skeleton  (%zu joints)", mainJ);
                if (outlinerRow("skel", Icon_skeleton, label, false, 10 * dpi, &app.settings.showJoints, nullptr, "Click to list the joints"))
                    showJoints = !showJoints;
                if (showJoints) {
                    float h = std::min((float)sc.joints.size(), 12.0f) * ImGui::GetTextLineHeightWithSpacing() + 4;
                    ImGui::BeginChild("##joints", ImVec2(0, h), ImGuiChildFlags_None);
                    ImGuiListClipper clip;
                    clip.Begin((int)sc.joints.size());
                    while (clip.Step())
                        for (int j = clip.DisplayStart; j < clip.DisplayEnd; j++) {
                            const Joint& jt = sc.joints[j];
                            ImGui::PushID(j);
                            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 20 * dpi + std::min(jt.depth, 10) * 5.0f * dpi);
                            static const ImVec4 sideCol[3] = { ImVec4(0.95f, 0.80f, 0.25f, 1), ImVec4(0.35f, 0.60f, 1.0f, 1), ImVec4(1.0f, 0.38f, 0.35f, 1) };
                            ImGui::PushStyleColor(ImGuiCol_Text, sideCol[std::clamp(jt.side, 0, 2)]);
                            if (ImGui::Selectable(jt.name.c_str(), g_selJoint == j, ImGuiSelectableFlags_AllowDoubleClick)) {
                                g_selJoint = j;
                                if (ImGui::IsMouseDoubleClicked(0)) frameJoint(app, j);
                            }
                            ImGui::PopStyleColor();
                            ImGui::PopID();
                        }
                    ImGui::EndChild();
                }
            }
        }
    }
    // Characters added to the scene (Import > Add as a character)
    for (int k = 0; k < (int)sc.extras.size(); k++) {
        Scene::ExtraChar& e = sc.extras[k];
        if (e.removed) continue;
        char cat[160];
        snprintf(cat, sizeof(cat), "Character %d###xc%d", k + 2, k);
        if (!outlinerCategory(cat, Icon_character, -1)) continue;
        char id[32];
        snprintf(id, sizeof(id), "xcr%d", k);
        if (outlinerRow(id, Icon_character, e.name.c_str(), app.selKind == App::SelExtra && app.selIndex == k, 0, nullptr, nullptr, "This character: move it with the gizmo, pick its animation"))
            selectItem(app, App::SelExtra, k);
        for (int i = 0; i < (int)sc.meshes.size(); i++) {
            Mesh& m = sc.meshes[i];
            if (m.owner != k + 1 || m.deleted) continue;
            snprintf(id, sizeof(id), "xm%d", i);
            bool rc = false;
            bool sel = (app.selKind == App::SelMesh && app.selIndex == i) || inMulti(app, App::GroupMeshes, i);
            g_rowDropType = "STAGER_MAT";
            if (outlinerRow(id, app.physics.clothVertices(i) ? Icon_cloth : Icon_mesh, m.name.c_str(), sel, 10 * dpi, &m.visible, &m.locked, nullptr, &rc))
                itemClicked(app, App::GroupMeshes, App::SelMesh, i);
            if (g_rowDropped.size() == sizeof(int)) { int mat; std::memcpy(&mat, g_rowDropped.data(), sizeof(int)); if (mat >= 0 && mat < (int)app.scene.materials.size()) assignDroppedMaterial(app, (int)i, mat, -1); }
            if (rc) { g_ctxKind = App::GroupMeshes; g_ctxIndex = i; ImGui::OpenPopup("##itemctx"); }
        }
        if (e.jointCount > 0) {
            char label[64];
            snprintf(label, sizeof(label), "Skeleton  (%d joints)", e.jointCount);
            snprintf(id, sizeof(id), "xs%d", k);
            outlinerRow(id, Icon_skeleton, label, false, 10 * dpi, &app.settings.showJoints, nullptr, nullptr);
        }
    }
    {   // Objects (props) added next to the character
        int props = 0;
        for (const Mesh& m : sc.meshes) if (m.prop && !m.deleted) props++;
        if (props > 0 && outlinerCategory("Objects", Icon_mesh, props)) {
            for (int i = 0; i < (int)sc.meshes.size(); i++) {
                Mesh& m = sc.meshes[i];
                if (!m.prop || m.deleted) continue;
                char id[32];
                snprintf(id, sizeof(id), "p%d", i);
                bool rc = false;
                bool sel = (app.selKind == App::SelMesh && app.selIndex == i) || inMulti(app, App::GroupMeshes, i);
                std::string label = m.name.empty() ? nameOf(m.sourcePath) : m.name;
                g_rowDropType = "STAGER_MAT";
                if (outlinerRow(id, Icon_mesh, label.c_str(), sel, 0, &m.visible, &m.locked, m.sourcePath.c_str(), &rc))
                    itemClicked(app, App::GroupMeshes, App::SelMesh, i);
                if (g_rowDropped.size() == sizeof(int)) { int mat; std::memcpy(&mat, g_rowDropped.data(), sizeof(int)); if (mat >= 0 && mat < (int)app.scene.materials.size()) assignDroppedMaterial(app, (int)i, mat, -1); }
                if (rc) { g_ctxKind = App::GroupMeshes; g_ctxIndex = i; ImGui::OpenPopup("##itemctx"); }
            }
        }
    }
    if (!sc.clips.empty() && outlinerCategory("Animations", Icon_animation, (int)sc.clips.size())) {
        for (int i = 0; i < (int)sc.clips.size(); i++) {
            char id[32];
            snprintf(id, sizeof(id), "c%d", i);
            std::string label = sc.clips[i].name + (sc.currentClip == i ? "  (playing)" : "");
            bool rc = false;
            ClipPayload cpl{ &sc, i };
            g_rowDragType = "STAGER_CLIP"; g_rowDragData = &cpl; g_rowDragSize = sizeof(cpl);
            if (outlinerRow(id, Icon_animation, label.c_str(), app.selKind == App::SelClip && app.selIndex == i, 0, nullptr, nullptr, "Click to play. Right-click: delete, add to the sequence.", &rc)) {
                selectItem(app, App::SelClip, i);
                if (sc.currentClip != i) playClip(app, i);
            }
            if (rc) { selectItem(app, App::SelClip, i); ImGui::OpenPopup("##clipctx"); }
        }
        if (ImGui::BeginPopup("##clipctx")) {
            if (app.selKind == App::SelClip && app.selIndex >= 0 && app.selIndex < (int)sc.clips.size()) {
                if (ImGui::MenuItem("Play")) playClip(app, app.selIndex);
                if (ImGui::MenuItem("Add to sequence")) {
                    sc.updateSequence(); Scene::SeqItem it; it.clip = app.selIndex; it.blend = 0; it.start = sc.sequenceLength();
                    sc.sequence.push_back(it); sc.sequenceOn = true; app.showSequencer = true; app.timeJumped = true;
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Delete clip", "Del")) deleteSelectedOne(app);
            }
            ImGui::EndPopup();
        }
    }
    if ((!sc.cameras.empty() || !app.userCameras.empty()) && outlinerCategory("Cameras", Icon_camera, (int)(sc.cameras.size() + app.userCameras.size()))) {
        if (outlinerRow("orbit", Icon_camera, "Perspective camera", app.activeCamera < 0 && app.viewCam < 0, 0)) { setActiveOrbit(app); app.selKind = App::SelNone; app.selIndex = -1; }
        for (int i = 0; i < (int)sc.cameras.size(); i++) {
            char id[32];
            snprintf(id, sizeof(id), "fc%d", i);
            std::string label = sc.cameras[i].name + "  (FBX)";
            if (outlinerRow(id, Icon_camera, label.c_str(), app.activeCamera == i, 0, nullptr, nullptr, "Click to look through it")) pickFileCamera(app, i);
        }
        kindList(app, App::GroupCameras, (int)app.userCameras.size(), [&](int i, float indent) {
            char id[32];
            snprintf(id, sizeof(id), "uc%d", i);
            bool rc = false;
            bool sel = (app.selKind == App::SelCamera && app.selIndex == i) || inMulti(app, App::GroupCameras, i);
            if (outlinerRow(id, Icon_camera, app.userCameras[i].name.c_str(), sel, indent, nullptr, nullptr, "Click to look through this saved view", &rc)) {
                itemClicked(app, App::GroupCameras, App::SelCamera, i);
                setViewCam(app, i);   // look through it: moving the view moves this camera (keyable: S keys it)
            }
            return rc;
        });
    }
    {
        int clothCount = 0;
        for (size_t i = 0; i < sc.meshes.size(); i++) if (app.physics.clothVertices((int)i)) clothCount++;
        if (clothCount > 0 && outlinerCategory("Clothing", Icon_cloth, clothCount)) {
            for (size_t i = 0; i < sc.meshes.size(); i++) {
                if (!app.physics.clothVertices((int)i)) continue;
                char id[32];
                snprintf(id, sizeof(id), "cl%zu", i);
                if (outlinerRow(id, Icon_cloth, sc.meshes[i].name.c_str(), app.selKind == App::SelMesh && app.selIndex == (int)i, 0, &sc.meshes[i].visible))
                    selectItem(app, App::SelMesh, (int)i);
            }
        }
    }
    if (outlinerCategory("Lights", Icon_light, 3 + app.settings.lightCount + 1)) {
        const char* names[3] = { "Key light", "Fill light", "Rim light" };
        for (int i = 0; i < 3; i++) {
            char id[16];
            snprintf(id, sizeof(id), "sl%d", i);
            LightSettings* sl = studioLight(app, i);
            if (sl->removed) continue;
            bool rc = false;
            if (outlinerRow(id, Icon_sun, names[i], app.selKind == App::SelStudioLight && app.selIndex == i, 0, &sl->enabled, nullptr,
                            "Part of the look preset - edit it freely; the preset button puts it back", &rc)) selectItem(app, App::SelStudioLight, i);
            if (rc) { g_ctxStudio = i; ImGui::OpenPopup("##studioctx"); }
        }
        kindList(app, App::GroupLights, app.settings.lightCount, [&](int i, float indent) {
            ExtraLight& l = app.settings.lights[i];
            char id[16];
            snprintf(id, sizeof(id), "xl%d", i);
            int icon = lightIcon(l.type);
            bool rc = false;
            bool sel = (app.selKind == App::SelLight && app.selIndex == i) || inMulti(app, App::GroupLights, i);
            if (outlinerRow(id, icon, l.name, sel, indent, &l.enabled, nullptr, nullptr, &rc)) itemClicked(app, App::GroupLights, App::SelLight, i);
            return rc;
        });
        std::string sky = app.settings.hdri ? std::string("Sky: ") + app.settings.hdriName : std::string("Sky (gradient)");
        if (outlinerRow("sky", Icon_sky, sky.c_str(), false, 0, &app.settings.skyLighting, nullptr, "Sky light (the eye turns it off): settings are in the Lighting panel")) ImGui::SetWindowFocus("###lights");
    }
    if (!app.colliders.empty() && outlinerCategory("Colliders", Icon_collider, (int)app.colliders.size())) {
        kindList(app, App::GroupColliders, (int)app.colliders.size(), [&](int i, float indent) {
            App::Collider& c = app.colliders[i];
            char id[16];
            snprintf(id, sizeof(id), "co%d", i);
            bool rc = false;
            bool sel = (app.selKind == App::SelCollider && app.selIndex == i) || inMulti(app, App::GroupColliders, i);
            if (outlinerRow(id, Icon_collider, c.name.c_str(), sel, indent, &c.enabled, nullptr, nullptr, &rc)) {
                if (c.linkedMesh >= 0) selectItem(app, App::SelMesh, c.linkedMesh); else itemClicked(app, App::GroupColliders, App::SelCollider, i);
            }
            return rc;
        });
    }
    if (!app.snapshots.empty() && outlinerCategory("Snapshots", Icon_snapshot, (int)app.snapshots.size())) {
        kindList(app, App::GroupSnapshots, (int)app.snapshots.size(), [&](int i, float indent) {
            char id[16];
            snprintf(id, sizeof(id), "sn%d", i);
            bool rc = false;
            bool sel = (app.selKind == App::SelSnapshot && app.selIndex == i) || inMulti(app, App::GroupSnapshots, i);
            if (outlinerRow(id, Icon_snapshot, app.snapshots[i].name.c_str(), sel, indent, &app.snapshots[i].visible, nullptr, nullptr, &rc))
                itemClicked(app, App::GroupSnapshots, App::SelSnapshot, i);
            return rc;
        });
    }
    outlinerContextMenus(app);
    ImGui::PopStyleVar();
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::TextDisabled("Ctrl+click to select several - right-click to group");

    // Everything about the selected item lives here (lights, meshes, cameras, groups...)
    if (beginSection("Details")) {
        detailsPanel(app);
        endSection();
    }
    if (!sc.warnings.empty() && beginSection("Warnings", false)) {
        for (const std::string& w : sc.warnings) ImGui::TextWrapped("- %s", w.c_str());
        endSection();
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// Lights panel
// ---------------------------------------------------------------------------
// Lighting, in one place: the setup, every light, what the sky does, the background and floor.
static void lightsWindow(App& app) {
    RenderSettings& s = app.settings;
    if (!app.showLook) return;
    if (!ImGui::Begin(IL(IC_LIGHT, "Lighting###lights"), &app.showLook)) { ImGui::End(); return; }
    const float dpi = ImGui::GetStyle().FontScaleDpi;

    // ---- 1. Setup: a starting point, and how the lights move
    {
        leftLabel("Setup");
        if (ImGui::BeginCombo("##setup", kPresetNames[std::clamp(g_lastPreset, 0, kPresetCount - 1)])) {
            for (int i = 0; i < kPresetCount; i++) {
                if (ImGui::Selectable(kPresetNames[i], g_lastPreset == i)) applyPreset(app, i);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", kPresetTips[i]);
            }
            ImGui::EndCombo();
        }
        helpMarker("A lighting setup: the key / fill / rim lights, sky and background. Pick one, then change anything below.\nIt doesn't change the renderer (real-time / ray traced / stylized).");
        int follow = s.lightsFollowCamera ? 1 : s.lightsFollowModel ? 2 : 0;
        const char* fl[] = { "Fixed in the world", "Follow the camera", "Follow the model" };
        if (lCombo("Lights move", &follow, fl, 3)) { s.lightsFollowCamera = follow == 1; s.lightsFollowModel = follow == 2; }
        helpMarker("Fixed: lights stay put like a real studio.\nFollow the camera: the side you look at stays lit.\nFollow the model: the setup turns with the character.\nTip: Shift + left-drag in the viewport turns the key light.");
    }

    // ---- 2. Lights: one row each - on/off, name (click to edit on the left), brightness
    if (beginSection("Lights")) {
        auto row = [&](const char* id, int icon, const char* name, bool* on, float* intensity, float* color, bool selected, App::SelKind kind, int index) {
            ImGui::PushID(id);
            ImGui::Checkbox("##on", on);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("On / off");
            ImGui::SameLine();
            iconImage(icon, ImGui::GetTextLineHeight());
            ImGui::SameLine();
            float rest = ImGui::GetContentRegionAvail().x;
            float nameW = std::max(60.0f * dpi, rest * 0.42f);
            if (ImGui::Selectable(name, selected, 0, ImVec2(nameW, 0))) selectItem(app, kind, index);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Click to edit it (direction, softness...) in Transform on the left, or with the gizmo.");
            ImGui::SameLine();
            ImGui::ColorEdit3("##c", color, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::SliderFloat("##i", intensity, 0.0f, 10.0f, "%.2f");
            ImGui::PopID();
        };
        const char* names[3] = { "Key", "Fill", "Rim" };
        LightSettings* st[3] = { &s.key, &s.fill, &s.rim };
        for (int i = 0; i < 3; i++) {
            if (st[i]->removed) continue;
            char id[8]; snprintf(id, sizeof(id), "s%d", i);
            row(id, Icon_sun, names[i], &st[i]->enabled, &st[i]->intensity, st[i]->color, app.selKind == App::SelStudioLight && app.selIndex == i, App::SelStudioLight, i);
        }
        for (int i = 0; i < s.lightCount; i++) {
            ExtraLight& l = s.lights[i];
            char id[8]; snprintf(id, sizeof(id), "e%d", i);
            row(id, lightIcon(l.type), l.name, &l.enabled, &l.intensity, l.color,
                app.selKind == App::SelLight && app.selIndex == i, App::SelLight, i);
        }
        if (ImGui::Button("+ Add light")) ImGui::OpenPopup("##addlightpop");
        if (ImGui::BeginPopup("##addlightpop")) {
            if (ImGui::MenuItem("Point")) addLight(app, LightOmni);
            if (ImGui::MenuItem("Spot")) addLight(app, LightSpot);
            if (ImGui::MenuItem("Sun (directional)")) addLight(app, LightDirectional);
            if (ImGui::MenuItem("Area (soft panel)")) addLight(app, LightArea);
            for (int i = 0; i < 3; i++)
                if (st[i]->removed) {
                    std::string l = std::string(names[i]) + " light (bring back)";
                    if (ImGui::MenuItem(l.c_str())) st[i]->removed = false;
                }
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        ImGui::Checkbox("Shadows", &s.shadows);
        endSection();
    }

    // ---- 3. Sky: soft light from all around (none, the studio gradient, or an HDRI photo)
    if (beginSection("Sky light")) {
        int mode = s.hdri ? 2 : s.skyLighting ? 1 : 0;
        leftLabel("Sky");
        if (ImGui::RadioButton("None##sky", mode == 0)) { s.hdri = false; s.skyLighting = false; }
        ImGui::SameLine();
        if (ImGui::RadioButton("Studio##sky", mode == 1)) { s.hdri = false; s.skyLighting = true; }
        ImGui::SameLine();
        if (ImGui::RadioButton("HDRI##sky", mode == 2)) { s.skyLighting = true; if (app.envPath.empty()) hdriDialog(app); else s.hdri = true; }
        helpMarker("None: only your lights light the model.\nStudio: a soft gradient from above and a bounce from the floor.\nHDRI: a 360 photo of a real place lights the model and shows in reflections.");
        if (mode == 1) {
            lColor3("Sky colour", s.skyColor);
            lColor3("Floor bounce", s.groundColor);
            helpMarker("A soft, fixed colour from below (ambient). The live bounce from your lights is 'Bounce light' below.");
            lSliderFloat("Strength##sky", &s.ambient, 0.0f, 2.0f);
        } else if (mode == 2) {
            leftLabel("Image");
            if (ImGui::Button(app.envPath.empty() ? "Load .hdr..." : s.hdriName, ImVec2(-FLT_MIN, 0))) hdriDialog(app);
            helpMarker("An equirectangular .hdr photo (free ones at polyhaven.com).");
            lSliderFloat("Strength##hdri", &s.hdriIntensity, 0.0f, 5.0f);
            lSliderFloat("Rotation##hdri", &s.hdriRotation, -180.0f, 180.0f, "%.0f deg");
        }
        {
            int b = s.bounce > 200 ? 100 : s.bounce;
            if (lSliderInt("Bounce light", &b, 0, 200, "%d%%")) s.bounce = (uint8_t)std::clamp(b, 0, 200);
            helpMarker("Live bounce: your lights hit the floor (or the studio backdrop) and that light comes back up onto the model,\nin the floor's colour, darker where the model's own shadow lies. It follows the lights as you move them.\nReal-time only (ray tracing bounces light for real). Needs 'Sky lights the model'.");
        }
        lSliderFloat("Reflections", &s.reflections, 0.0f, 2.0f);
        endSection();
    }

    // ---- 4. Background & floor (what's behind the model; the floor only catches shadows unless shown)
    if (beginSection("Background & floor")) {
        const char* names[] = { "Studio (backdrop)", "Dark", "Off-white", "Navy (reel)", "Custom" };
        const int toPreset[] = { 5, 0, 2, 3, 4 };
        int preset = s.bgPreset == 5 ? 0 : s.bgPreset == 0 ? 1 : s.bgPreset == 2 ? 2 : s.bgPreset == 3 ? 3 : 4;   // (light grey: older scenes, shown as Custom)
        if (s.hdri) {
            lCheckbox("HDRI as background", &s.hdriBackground);
            if (s.hdriBackground) lSliderFloat("Background blur", &s.hdriBlur, 0.0f, 1.0f);
        }
        if (!(s.hdri && s.hdriBackground)) {
            if (lCombo("Background", &preset, names, 5)) setBackground(s, toPreset[preset]);
            helpMarker("Studio: a seamless paper backdrop mesh that curves up behind the character, and a mirror ball, in a dark room.\nThe backdrop is a locked prop in the Outliner - give it any material in the Materials panel.\nDark: the plain dark gradient.");
            int* toCustom = s.bgPreset == 5 ? nullptr : &s.bgPreset;   // (studio keeps its backdrop when you tint the room)
            lColor3(s.bgPreset == 5 ? "Room top" : "Top colour", s.bgTop, toCustom);
            lColor3(s.bgPreset == 5 ? "Room bottom" : "Bottom colour", s.bgBottom, toCustom);
        }
        lSliderFloat("Vignette", &s.vignette, 0.0f, 1.0f);
        bool floor = s.floorStyle == 1;
        if (s.bgPreset == 5) {
            bool mb = mirrorBallShown(app);
            if (lCheckbox("Mirror ball", &mb)) setMirrorBall(app, mb);
            helpMarker("A chrome reference ball beside the character: shows where every light sits.\nIt's a prop - move it with the gizmo. Add > Shape has a matte grey ball too.");
            int bd = -1;
            for (int i = 0; i < (int)app.scene.meshes.size(); i++) if (app.scene.meshes[i].stage == 1 && !app.scene.meshes[i].deleted) { bd = i; break; }
            if (bd >= 0 && !app.scene.meshes[bd].parts.empty()) {
                const int mi = app.scene.meshes[bd].parts[0].material;
                if (mi >= 0 && mi < (int)app.scene.materials.size()) {
                    Material& bm = app.scene.materials[mi];
                    lColor3("Backdrop colour", bm.baseColor);
                    lSliderFloat("Backdrop roughness", &bm.roughness, 0.04f, 1.0f);
                }
                if (ImGui::Button("Fit backdrop to character", ImVec2(-1, 0))) {
                    Mesh& m = app.scene.meshes[bd];
                    updateBounds(app);
                    const float k = std::max(1.0f, (app.boundsMax.y - app.boundsMin.y) / 1.8f);
                    const Vec3 c = (app.boundsMin + app.boundsMax) * 0.5f;
                    Mat4 sc = Mat4::identity(); sc.m[0][0] = sc.m[1][1] = sc.m[2][2] = k;
                    m.userXform = translation(Vec3(c.x, app.scene.groundHeight, c.z)) * sc;
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Centres the backdrop under the character again and sizes it to them.");
            }
        } else {
        if (lCheckbox("Show floor", &floor)) s.floorStyle = floor ? 1 : 0;
        helpMarker("An endless floor that melts into the background. Off = invisible, it only catches the shadow.");
        lCheckbox("Floor shadow", &s.groundShadow);
        if (s.groundShadow) lSliderFloat("Shadow strength", &s.groundShadowOpacity, 0.0f, 1.0f);
        }
        if (s.floorStyle == 1 && s.bgPreset != 5) {
            {
                bool link = s.floorLink == 1;
                if (lCheckbox("Floor = bottom colour", &link)) s.floorLink = link ? 1 : 0;
                helpMarker("On: the floor is the background's bottom colour, shaded the same, so they always match\n(only shadows and the spotlight show on it). Off: pick its own colour and how it's lit.");
                if (!link) {
                    lColor3("Floor colour", s.floorColor);
                    bool match = s.floorMatch == 1;
                    if (lCheckbox("Match background", &match)) s.floorMatch = match ? 1 : 0;
                    helpMarker("On: the floor shows the colour you picked whatever the lights do. Off: it's lit by your lights.");
                }
            }
            lSliderFloat("Floor spotlight", &s.floorPool, 0.0f, 1.0f);
            helpMarker("Darkens the floor away from the model, like a stage spot. 0 = evenly lit.");
            lSliderFloat("Floor reach", &s.floorFog, 2.0f, 40.0f, s.floorFog >= 39.5f ? "endless" : "%.0fx model");
            helpMarker("How far the floor goes before it melts into the background. All the way right: endless, to the horizon.");
            lSliderFloat("Atmosphere", &s.atmosphere, 0.0f, 1.0f);
            helpMarker("How quickly the floor fades into the background past its reach.");
            lSliderFloat("Grid lines", &s.floorLines, 0.0f, 1.5f);
            lSliderFloat("Tile size", &s.floorTile, 0.1f, 5.0f, "%.2f m");
            helpMarker("Size of the floor's grid squares (the checker and lines scale with it).");
        }
        endSection();
    }

    // ---- 5. Shadow quality (rarely needed)
    if (beginSection("Shadow quality", false)) {
        lSliderFloat("Key softness", &s.key.softness, 0.0f, 60.0f, "%.1f deg");
        helpMarker("Size of the key light. Bigger = softer shadows (ray tracing uses each light's own size).");
        const int shadowValues[] = { 512, 1024, 2048, 4096 };
        const char* shadowNames[] = { "512", "1024", "2048", "4096" };
        int shIdx = 2;
        for (int i = 0; i < 4; i++) if (s.shadowSize == shadowValues[i]) shIdx = i;
        if (lCombo("Shadow map", &shIdx, shadowNames, 4)) s.shadowSize = shadowValues[shIdx];
        helpMarker("Real-time shadow sharpness. 1024 is fast, 4096 is crisp.");
        lSliderFloat("Highlight softness", &s.highlightSoftness, -0.5f, 0.5f, "%+.2f");
        helpMarker("Softens (+) or sharpens (-) the highlights on every material at once.");
        endSection();
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// Visuals panel: style, renderer, display, background, environment, joints, performance
// ---------------------------------------------------------------------------
static void visualsWindow(App& app) {
    RenderSettings& s = app.settings;
    if (!app.showVisuals) return;
    if (!ImGui::Begin(IL(IC_EYE, "Visuals###visuals"), &app.showVisuals)) { ImGui::End(); return; }

    if (beginSection("Style & renderer")) {
        leftLabel("Style");
        // Three looks, one choice: real-time PBR, ray traced (path traced) PBR, or toon
        if (ImGui::RadioButton("Real-time##style", s.mode == 0 && !s.rayTraced)) { s.mode = 0; s.rayTraced = false; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Realistic materials drawn instantly every frame - fast enough to scrub and play.");
        ImGui::SameLine();
        if (ImGui::RadioButton("Ray traced##style", s.mode == 0 && s.rayTraced)) { s.mode = 0; setRayTraced(app, true); }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("Path traced lighting: soft shadows from every light's size, real reflections and bounce light.\n"
                              "The image refines while nothing moves.");
        ImGui::SameLine();
        if (ImGui::RadioButton("Stylized##style", s.mode == 1)) { s.mode = 1; s.rayTraced = false; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Toon shading: flat tones, rim light and outlines.");
        if (s.rayTraced) {
            if (s.mode == 1) ImGui::TextColored(ImVec4(1, 0.75f, 0.3f, 1), "Ray tracing works with the Real-time materials only.");
            lSliderInt("Bounces", &s.rtBounces, 1, 8);
            helpMarker("How many times light bounces. 2-3 is plenty for characters; more is slower.");
            lSliderInt("Viewport samples", &s.rtMaxSamples, 16, 4096);
            helpMarker("The viewport stops refining here (and your GPU gets to rest).");
            lSliderFloat("Resolution scale", &s.rtScale, 0.25f, 1.0f, "%.2fx");
            helpMarker("Traces fewer pixels in the viewport and scales up. 0.5 is 4x faster.");
            leftLabel("Status");
            if (!app.renderer.rtError().empty()) ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "Unavailable");
            else ImGui::Text("%d / %d samples, %.0f ms each, %d tris", app.renderer.rtSampleCount(), s.rtMaxSamples, app.renderer.rtLastSampleMs, app.renderer.rtTriangles);
        }
        lCheckbox("Textures", &s.textures);
        helpMarker("Show texture maps. Off = plain material colours (cut-out hair still works).");
        lCheckbox("Clay override", &s.clay);
        helpMarker("Every material becomes one clay colour, like an animation playblast.");
        if (s.clay) {
            lColor3("Clay colour", s.clayColor);
            lSliderFloat("Clay roughness", &s.clayRoughness, 0.0f, 1.0f);
        }
        endSection();
    }
    if (beginSection("Display")) {
        int sm = shadingMode(s);
        const char* shades[] = { "Wireframe (4)", "Shaded (5)", "Textured (6)" };
        if (lCombo("Shading", &sm, shades, 3)) setShadingMode(s, sm);
        helpMarker("Like Maya: 4 wireframe, 5 shaded without textures, 6 textured.");
        bool wos = s.wireframe == 1;
        if (s.wireframe != 2 && lCheckbox("Wireframe on shaded", &wos)) s.wireframe = wos ? 1 : 0;
        lColor3("Wire colour", s.wireColor);
        lSliderFloat("Wire opacity", &s.wireOpacity, 0.05f, 1.0f);
        helpMarker("How solid the wireframe lines are. Lines behind other surfaces stay hidden.");
        ImGui::TextDisabled("Smooth preview: keys 1 / 2 / 3, or the viewport's Shading menu.");
        endSection();
    }
    if (beginSection("Camera lens")) {
        lSliderFloat("Lens", &app.orbit.focalLength, 12.0f, 200.0f, "%.0f mm");
        lSliderFloat("Chromatic aberration", &s.chromatic, 0.0f, 1.0f);
        helpMarker("Colour fringes towards the edges of the frame, like a real camera lens. Renders include it.");
        lSliderFloat("Exposure", &s.exposure, 0.1f, 4.0f);
        lCheckbox("Filmic tonemap (ACES)", &s.aces);
        helpMarker("Rolls off bright highlights smoothly like film. Realistic style only.");
        lCheckbox("Depth of field", &s.dof);
        helpMarker("Blurs what's nearer or further than the focus distance, like a real lens (Real-time and Stylized;\nrenders include it). Longer lenses and lower f-stops blur more.");
        if (s.dof) {
            bool autoF = s.focusDistance <= 0.0f;
            if (lCheckbox("Focus on the model", &autoF)) s.focusDistance = autoF ? 0.0f : std::max(0.1f, length((app.boundsMin + app.boundsMax) * 0.5f - buildCamera(app, 1.0f).position));
            if (!autoF) {
                lSliderFloat("Focus distance", &s.focusDistance, 0.05f, 50.0f, "%.2f m", ImGuiSliderFlags_Logarithmic);
                helpMarker("How far from the camera things are sharp.");
            }
            lSliderFloat("f-stop", &s.fStop, 1.0f, 22.0f, "f/%.1f", ImGuiSliderFlags_Logarithmic);
            helpMarker("f/1.4: a creamy, very blurred background. f/8 - f/16: most things sharp.");
        }
        lSliderFloat("Lens flare", &s.lensFlare, 0.0f, 1.0f);
        helpMarker("Coloured ghosts and a soft streak from the brightest spots (lights, glowing parts, the sun in an HDRI).");
        if (s.lensFlare > 0.0f) lSliderFloat("Flare threshold", &s.flareThreshold, 0.3f, 0.98f);
        endSection();
    }
    if (beginSection("Motion smear", s.smear)) {
        lCheckbox("Smear fast motion", &s.smear);
        helpMarker("2D animation smear frames in 3D: the parts that move fastest stretch back along their motion,\n"
                   "in jagged bands like speed lines. Automatic - it follows the animation. Real-time renderer.");
        if (s.smear) {
            lSliderFloat("Strength##smear", &s.smearStrength, 0.0f, 3.0f);
            lSliderFloat("Trail length", &s.smearLength, 0.5f, 8.0f, "%.1f frames");
            lSliderFloat("Starts at", &s.smearThreshold, 0.0f, 0.1f, "%.3f m/frame");
            helpMarker("How fast a part must move before it smears. Raise it so only the fastest swings (fists, feet) smear.");
            lSliderFloat("Jaggedness", &s.smearJagged, 0.0f, 1.0f);
            helpMarker("0: a smooth stretched trail. 1: zig-zag bands of different lengths (the 'seismograph' look).");
            lSliderFloat("Bands", &s.smearDensity, 2.0f, 60.0f, "%.0f per m");
            {   // where it may smear: a painted mask per mesh
                const bool meshSel = app.selKind == App::SelMesh && app.selIndex >= 0 && app.selIndex < (int)app.scene.meshes.size();
                const bool has = meshSel && smearSet(app.scene.meshes[app.selIndex]) >= 0;
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
                ImGui::BeginDisabled(!meshSel);
                if (ImGui::Button(app.paint.active && app.paint.target == 1 ? "Painting... (Done)" : has ? "Paint smear mask" : "Paint where it smears")) {
                    if (app.paint.active) endPaint(app); else startPaint(app, app.selIndex, 1);
                }
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip(meshSel ? "Paint on the selected mesh where the smear may stretch it:\nwhite smears, black stays put (the face, a weapon...)." : "Select a mesh first.");
                if (has) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Remove mask")) {
                        Mesh& m = app.scene.meshes[app.selIndex];
                        int k = smearSet(m);
                        const size_t sets = m.colorSetNames.size();
                        if (m.colors.size() >= m.vertices.size() * sets * 4) {
                            std::vector<float> c;
                            c.reserve(m.vertices.size() * (sets - 1) * 4);
                            for (size_t v = 0; v < m.vertices.size(); v++) for (size_t q = 0; q < sets; q++) if ((int)q != k) c.insert(c.end(), &m.colors[(v * sets + q) * 4], &m.colors[(v * sets + q) * 4] + 4);
                            m.colors.swap(c);
                        }
                        m.colorSetNames.erase(m.colorSetNames.begin() + k);
                        if (app.selIndex < (int)app.physics.clothMeshes.size() && app.physics.clothMeshes[app.selIndex].colorSet > k) app.physics.clothMeshes[app.selIndex].colorSet--;
                        app.renderer.uploadSmearMask(app.scene, app.selIndex);
                    }
                }
            }
        }
        endSection();
    }
    if (beginSection("Stylized", s.mode == 1)) {
        if (s.mode != 1) ImGui::TextDisabled("Switch Style to Stylized to see these.");
        lSliderInt("Tones", &s.toonBands, 2, 3);
        lSliderFloat("Edge softness", &s.toonSoftness, 0.0f, 0.3f);
        lColor3("Shadow tint", s.toonShadowTint);
        helpMarker("The colour the shade takes: multiplied with each material. Try a blue or purple for a painted look.");
        lCheckbox("Two shadow tones", &s.toonTwoTone);
        helpMarker("A second, deeper tone in the core of the shadow and in cast shadows, like a painted cel.");
        if (s.toonTwoTone) {
            lColor3("Deep tone", s.toonDeepTint);
            lSliderFloat("Deep starts", &s.toonDeepStart, 0.0f, 1.0f);
            lCheckbox("Cast shadows deep", &s.toonCastDeep);
        }
        lSliderFloat("Light colour in shade", &s.toonColorBleed, 0.0f, 1.0f);
        helpMarker("The key light's colour bleeds into the shadows (an orange key gives warm shade).");
        ImGui::TextDisabled("Each light's size / softness sets how soft its edge is:\nselect a light and change Softness (Size for spot / omni).");
        lSliderFloat("Rim width", &s.rimWidth, 0.0f, 1.0f);
        lSliderFloat("Rim softness", &s.rimSoftness, 0.005f, 0.4f);
        lSliderFloat("Rim strength", &s.rimStrength, 0.0f, 2.0f);
        lColor3("Rim colour", s.toonRimColor);
        helpMarker("Tints the rim light's own colour. The rim only shows where the Rim light is on.");
        lSliderFloat("Highlight size", &s.specSize, 0.0f, 1.0f);
        lSliderFloat("Highlight edge", &s.toonSpecSoftness, 0.0f, 0.2f);
        endSection();
    }
    if (beginSection("Look filter", s.filter > 0 || s.bloom > 0 || s.paperGrain > 0)) {
        lCombo("Filter", &s.filter, kFilterNames, IM_ARRAYSIZE(kFilterNames));
        helpMarker("A finishing pass over the whole image (like a compositor):\n"
                   "Painterly - Kuwahara: flattens detail into smooth paint strokes, keeps edges sharp (oil / gouache).\n"
                   "Halftone - shadows become printed dots.\nPosterize - a few flat tones.\n"
                   "Ink & paper - one ink colour in a few tones on paper, inked edges (a drawn look).\n"
                   "Comic dots - flat colours, Ben-Day dots in the shadows and ink lines (Spider-Verse style).");
        if (s.filter > 0) {
            lSliderFloat("Amount##filter", &s.filterStrength, 0.0f, 1.0f);
            if (s.filter == 1 || s.filter == 2 || s.filter == 5) lSliderFloat("Size##filter", &s.filterSize, 1.0f, 24.0f, "%.0f px");
            if (s.filter == 3 || s.filter == 4) lSliderFloat("Tones", &s.filterLevels, 2.0f, 10.0f, "%.0f");
            if (s.filter == 4) { lColor3("Ink colour", s.filterTint); lSliderFloat("Keep colour", &s.inkTint, 0.0f, 1.0f); }
        }
        lSliderFloat("Bloom", &s.bloom, 0.0f, 2.0f);
        helpMarker("Bright parts (rim lights, emissive) glow softly.");
        if (s.bloom > 0) lSliderFloat("Bloom threshold", &s.bloomThreshold, 0.3f, 1.0f);
        lSliderFloat("Paper grain", &s.paperGrain, 0.0f, 1.0f);
        helpMarker("Film / paper grain over the image.");
        endSection();
    }
    if (beginSection("Outlines (ink lines)", s.outline && (s.mode == 1 || s.outlineEverywhere))) {
        lCheckbox("Outlines", &s.outline);
        lCheckbox("In every renderer", &s.outlineEverywhere);
        helpMarker("Off: outlines only in the Stylized renderer. On: also in Real-time and Ray traced\n(drawn over the ray-traced image; costs one extra quick pass of the meshes).");
        lSliderFloat("Width", &s.outlineWidth, 0.0f, 8.0f, "%.1f px");
        lColor3("Colour##outline", s.outlineColor);
        helpMarker("Each object can have its own colour / width or no line: select it, Details > Outline.");
        lSliderFloat("Hand-drawn", &s.outlineWobble, 0.0f, 1.0f);
        helpMarker("The line gets thicker and thinner along its length, like pen pressure in a drawing.");
        if (s.outlineWobble > 0) lSliderFloat("Wobble scale", &s.outlineWobbleScale, 1.0f, 40.0f, "%.0f");
        lSliderFloat("Thinner far away", &s.outlineDepthThin, 0.0f, 1.0f);
        endSection();
    }
    ImGui::End();
}


// ---------------------------------------------------------------------------
// Edit > Preferences: how the tools and the interface behave (saved between sessions)
// ---------------------------------------------------------------------------
static void associateStageFiles(App& app);
static void prefsWindow(App& app) {
    if (!app.showPrefs) return;
    RenderSettings& s = app.settings;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    ImGui::SetNextWindowSize(ImVec2(440 * dpi, 560 * dpi), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    if (!ImGui::Begin("Preferences###prefs", &app.showPrefs, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) { ImGui::End(); return; }
    if (beginSection("Interface")) {
        int pct = (int)std::lround(app.uiScale * 100);
        if (lSliderInt("Interface size", &pct, 70, 200, "%d%%")) app.uiScale = pct / 100.0f;
        helpMarker("Makes all text and controls bigger or smaller (on top of Windows' display scaling).");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::SmallButton("Open .stage files with Stager")) associateStageFiles(app);
        helpMarker("Double-clicking a .stage file in Explorer then opens it in this copy of Stager.");
        endSection();
    }
    if (beginSection("Viewport")) {
        lCheckbox("Helper grid", &s.grid);
        lSliderFloat("Grid opacity", &s.gridOpacity, 0.0f, 3.0f, "%.2f");
        helpMarker("How strong the grid lines are.");
        lSliderFloat("Grid reach", &s.gridReach, 20.0f, 2000.0f, "%.0f squares", ImGuiSliderFlags_Logarithmic);
        helpMarker("How far away the grid still shows before it fades out.");
        lSliderFloat("Gizmo size", &app.gizmoSize, 0.04f, 0.35f);
        helpMarker("Size of the move / rotate / scale handles. Shortcut: + and - keys.");
        lSliderFloat("Wire opacity", &s.wireOpacity, 0.05f, 1.0f);
        lCheckbox("Wireframe in renders", &s.wireInRenders);
        helpMarker("Keep the wireframe in rendered stills and videos when it's on in the viewport (real-time renders).");
        subHeading("Joints");
        lCheckbox("Show joints", &s.showJoints);
        lCheckbox("X-ray##joints", &s.jointsXRay);
        helpMarker("Draw joints through the mesh.");
        lSliderFloat("Joint size", &s.jointSize, 0.2f, 4.0f, "%.1fx");
        lCheckbox("Joints in renders", &app.jointsInRenders);
        endSection();
    }
    if (beginSection("Tools")) {
        lSliderFloat("Grid snap step", &app.snapStep, 0.01f, 1.0f, "%.2f m");
        helpMarker("Distance moved per step while snapping (hold X, or the snap button in the toolbar).");
        lCheckbox("Snap to world grid", &app.snapAbsolute);
        helpMarker("Off: moves go in whole steps from where the object started (distance snapping).\nOn: the object lands exactly on the world grid lines.");
        lSliderFloat("Rotate snap step", &app.rotSnap, 1.0f, 90.0f, "%.0f deg");
        lCheckbox("Gizmo in local space", &app.gizmoLocal);
        helpMarker("Move / rotate along the object's own axes instead of the world's.");
        endSection();
    }
    if (beginSection("Camera")) {
        lCheckbox("Smooth playback", &app.smoothPlayback);
        helpMarker("Off (like Maya): playback shows whole frames, so the scene frame rate is what you see (12 fps looks steppy).\nOn: blends between frames for silky motion at any rate.");
        lSliderFloat("Orbit speed", &app.orbitSpeed, 0.2f, 3.0f, "%.2fx");
        lSliderFloat("Zoom speed", &app.zoomSpeed, 0.2f, 3.0f, "%.2fx");
        helpMarker("Right-drag dolly and the mouse wheel.");
        endSection();
    }
    if (beginSection("Simulation")) {
        lSliderInt("Cache memory", &app.cacheMB, 128, 8192, "%d MB");
        helpMarker("Most memory the cloth / hair cache (bake) may use. Lower it if your PC runs short of RAM.");
        endSection();
    }
    if (beginSection("Performance")) {
        {
            const char* fl[] = { "Monitor rate (vsync)", "Unlimited" };
            lCombo("Frame rate", &app.frameLimit, fl, 2);
            helpMarker("Monitor rate: smooth and cool, never faster than your screen (recommended on laptops).\n"
                       "Unlimited: as fast as the GPU goes - higher FPS numbers, more heat and fan noise.");
        }
        std::string current = g_gpuChoice == "auto" ? "Auto (fastest GPU)" : g_gpuChoice == "power" ? "Power saving GPU" : g_gpuChoice;
        if (lBeginCombo("GPU", current.c_str())) {
            auto pick = [&](const char* label, const std::string& value) {
                if (ImGui::Selectable(label, g_gpuChoice == value)) {
                    if (g_gpuChoice != value) app.gpuChanged = true;
                    g_gpuChoice = value;
                    saveSettingsFile(savedBackground(s.bgPreset));
                }
            };
            pick("Auto (fastest GPU)", "auto");
            pick("Power saving GPU", "power");
            for (const GpuInfo& g : g_gpus) {
                char label[300];
                snprintf(label, sizeof(label), "%s  (%zu MB)", g.name.c_str(), g.vramMB);
                pick(label, g.name);
            }
            ImGui::EndCombo();
        }
        helpMarker("Which graphics card renders. Auto picks the fastest. Takes effect after a restart.");
        if (app.gpuChanged) ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1), "Restart the app to switch GPU.");
        const int msaaValues[] = { 1, 2, 4, 8 };
        const char* msaaNames[] = { "Off", "2x", "4x", "8x" };
        int msaaIdx = 0;
        for (int i = 0; i < 4; i++) if (s.msaa == msaaValues[i]) msaaIdx = i;
        if (lCombo("Anti-aliasing", &msaaIdx, msaaNames, 4)) s.msaa = msaaValues[msaaIdx];
        helpMarker("Smooths jagged edges (MSAA). Also makes cut-out hair soft (alpha to coverage).");
        lCheckbox("Backface culling", &s.backfaceCulling);
        lCheckbox("Power saver", &app.powerSaver);
        helpMarker("When nothing moves the viewport stops redrawing. Keeps laptops cool.");
        endSection();
    }
    ImGui::Separator();
    if (ImGui::Button("Reset to defaults")) {
        App d;
        app.gizmoSize = d.gizmoSize; app.snapStep = d.snapStep; app.rotSnap = d.rotSnap; app.orbitSpeed = d.orbitSpeed;
        app.zoomSpeed = d.zoomSpeed; app.uiScale = d.uiScale; app.cacheMB = d.cacheMB; app.gizmoLocal = false;
        RenderSettings rd;
        s.grid = rd.grid; s.gridOpacity = rd.gridOpacity; s.gridReach = rd.gridReach; s.jointSize = rd.jointSize; s.jointsXRay = rd.jointsXRay;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Saved automatically.");
    ImGui::End();
}

// ---------------------------------------------------------------------------
// Materials panel: material balls + editor
// ---------------------------------------------------------------------------
// Material panel layout (Marmoset): main groups are bars that always show; the rest are lighter fold-outs.
static void matMainHeading(const char* text) {
    ImGui::Spacing();
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x, h = ImGui::GetFrameHeight();
    ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + w, p.y + h), IM_COL32(58, 60, 66, 255), 3.0f);
    ImGui::SetCursorScreenPos(ImVec2(p.x + 8, p.y + (h - ImGui::GetFontSize()) * 0.5f));
    if (g_fontBold) ImGui::PushFont(g_fontBold, 0.0f);
    ImGui::TextUnformatted(text);
    if (g_fontBold) ImGui::PopFont();
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h + ImGui::GetStyle().ItemSpacing.y));
}
static bool matSection(const char* label, bool defaultOpen = false) {
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.34f, 0.35f, 0.39f, 1));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.40f, 0.41f, 0.46f, 1));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0.42f, 0.43f, 0.48f, 1));
    bool open = ImGui::CollapsingHeader(label, defaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : 0);
    ImGui::PopStyleColor(3);
    if (open) ImGui::Indent(4.0f);
    return open;
}
static void matSectionEnd() { ImGui::Unindent(4.0f); ImGui::Spacing(); }

static void materialEditor(App& app, Material& m) {
    {
        leftLabel("Preset");
        if (ImGui::BeginCombo("##preset", m.preset >= 0 && m.preset < IM_ARRAYSIZE(kMaterialPresets) ? kMaterialPresets[m.preset] : "Apply a preset...")) {
            for (int i = 0; i < IM_ARRAYSIZE(kMaterialPresets); i++)
                if (ImGui::Selectable(kMaterialPresets[i], m.preset == i)) applyMaterialPreset(m, i);
            ImGui::EndCombo();
        }
        g_labelPending = false;
        helpMarker("Presets set the shading model too: Hair (realistic) and Stylized hair switch to their own hair shaders;\nevery other preset uses the standard one.");
    }
    // Marmoset-style: the main groups always show (Surface, Texture Maps), the rest fold away.
    const bool hairModel = m.shading == 1, stylized = m.shading == 2;
    auto notFor = [&](bool off, const char* why) {   // greys out what this shading model doesn't use (same layout for all)
        if (off) { ImGui::BeginDisabled(); }
        return [off, why]() { if (off) { ImGui::EndDisabled(); ImGui::TextDisabled("%s", why); } };
    };
    {
        const char* models[] = { "Standard (PBR)", "Hair (realistic)", "Hair (stylized)" };
        int sm = std::clamp(m.shading, 0, 2);
        if (lCombo("Shading model", &sm, models, 3)) m.shading = sm;
        helpMarker("Every material has the same settings. The hair models read the strands from the UVs;\nwhat a model doesn't use is greyed out.");
    }
    matMainHeading("Surface");
    lColor3("Base colour", m.baseColor);
    textureSlot(app, m, "Base colour map", TexBase, true, "Albedo / diffuse colour (sRGB).");
    if (m.texture >= 0) lCheckbox("Use maps", &m.useTexture);
    lSliderFloat("Roughness", &m.roughness, 0.04f, 1.0f);
    helpMarker("0 = sharp mirror-like highlight, 1 = broad chalky sheen. For hair: how wide the shine is.");
    { auto done = notFor(m.shading != 0, "(metal: Standard model only)"); lSliderFloat("Metallic", &m.metallic, 0.0f, 1.0f); done(); }
    lSliderFloat("Specular", &m.specular, 0.0f, 2.0f);
    helpMarker("How strong the highlight and reflections are (hair: the shine).");

    matMainHeading("Texture Maps");
    textureSlot(app, m, "Normal map", TexNormal, false, "Tangent-space normal map (the purple-blue one).");
    if (m.tex[TexNormal] >= 0) {
        lSliderFloat("Normal strength", &m.normalStrength, 0.0f, 2.0f);
        leftLabel("Flip");
        bool fx = m.normalFlip & 1, fz = (m.normalFlip & 2) != 0;
        if (ImGui::Checkbox("X##nfx", &fx)) m.normalFlip = (uint8_t)((m.normalFlip & ~1) | (fx ? 1 : 0));
        ImGui::SameLine(); ImGui::Checkbox("Y (DirectX)##nfy", &m.normalFlipY);
        ImGui::SameLine(); if (ImGui::Checkbox("Z##nfz", &fz)) m.normalFlip = (uint8_t)((m.normalFlip & ~2) | (fz ? 2 : 0));
        g_labelPending = false;
        helpMarker("Flip a channel of the normal map: Y for DirectX-style maps (Unreal, some Substance exports), X / Z for maps baked with other axes.");
    }
    textureSlot(app, m, "Packed ORM", TexORM, false, "AO in red, roughness in green, metallic in blue (Unreal / glTF style).");
    textureSlot(app, m, "Roughness map", TexRoughness, false, "Greyscale roughness (white = rough).");
    { auto done = notFor(m.shading != 0, ""); textureSlot(app, m, "Metallic map", TexMetallic, false, "Greyscale metal mask (white = metal)."); if (m.shading != 0) ImGui::EndDisabled(); (void)done; }
    textureSlot(app, m, "AO map", TexAO, false, "Ambient occlusion (dark in creases).");
    if (m.tex[TexAO] >= 0 || m.tex[TexORM] >= 0) lSliderFloat("AO strength", &m.aoStrength, 0.0f, 1.0f);

    if (hairModel && matSection("Hair strands", true)) {
        const char* dirs[] = { "Along U", "Along V" };
        lCombo("Strand direction", &m.hairDirection, dirs, 2);
        helpMarker("Which way the hair runs on the card's UVs (V for most hair cards: root at the top, tips at the bottom).");
        lSliderFloat("Anisotropy direction", &m.anisoAngle, -90.0f, 90.0f, "%.0f deg");
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) m.anisoAngle = 0;
        helpMarker("Turns the stretched highlight on the surface: 0 runs along the strands, +-90 runs across them. Right-click: reset.");
        lSliderFloat("Highlight shift", &m.hairShift, -0.5f, 0.5f);
        helpMarker("Moves the white highlight up or down the strand.");
        lSliderFloat("Second highlight", &m.hairSecondary, 0.0f, 2.0f);
        lSliderFloat("Second shift", &m.hairShift2, -0.5f, 0.5f);
        helpMarker("The wider, coloured highlight from light passing through the hair.");
        matSectionEnd();
    }
    if (stylized) {
        if (matSection("Clumps", true)) {
            const char* dirs[] = { "Along U", "Along V" };
            lCombo("Strand direction", &m.hairDirection, dirs, 2);
            lSliderFloat("Anisotropy direction", &m.anisoAngle, -90.0f, 90.0f, "%.0f deg");
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) m.anisoAngle = 0;
            lSliderFloat("Clumps", &m.shStrands, 1.0f, 24.0f, "%.0f");
            helpMarker("How many clumps across each card. Each one gets its own rounded shape, shade and tip.");
            lSliderFloat("Roundness", &m.shGroove, 0.0f, 1.5f);
            lSliderFloat("Colour variation", &m.shColorVariation, 0.0f, 0.4f);
            matSectionEnd();
        }
        if (matSection("Shine band")) {
            lColor3("Shine colour", m.shShineColor);
            lSliderFloat("Shine strength", &m.shShine, 0.0f, 3.0f);
            lSliderFloat("Shine crispness", &m.shShineSharp, 0.0f, 1.0f);
            helpMarker("0 = soft glossy highlight, 1 = crisp toon band.");
            lSliderFloat("Shine position", &m.hairShift, -0.5f, 0.5f);
            matSectionEnd();
        }
        if (matSection("Tips")) {
            lSliderFloat("Cut length", &m.shCut, 0.0f, 1.0f);
            helpMarker("How far up the card the tips are cut into points (hair cards). Leave at 0 on a sculpted hair mesh.");
            lSliderFloat("Cut variation", &m.shCutVariation, 0.0f, 1.0f);
            lSliderFloat("Pointiness", &m.shCutPointy, 0.1f, 4.0f);
            lCheckbox("Flip (tips at the other end)", &m.shFlipV);
            lCheckbox("Show strand map", &m.shDebug);
            matSectionEnd();
        }
        if (matSection("Colour gradient")) {
            lCheckbox("Gradient", &m.shGradient);
            if (m.shGradient) {
                lColor3("Root colour", m.shRootColor);
                lColor3("Tip colour", m.shTipColor);
                lSliderFloat("Position", &m.shGradientPos, 0.0f, 1.0f);
                lSliderFloat("Blend", &m.shGradientSoft, 0.0f, 1.0f);
            }
            matSectionEnd();
        }
    }
    if (matSection("Coat")) {
        auto done = notFor(m.shading != 0, "(Standard model only)");
        lSliderFloat("Coat", &m.coat, 0.0f, 1.0f);
        if (m.coat > 0) lSliderFloat("Coat roughness", &m.coatRoughness, 0.02f, 1.0f);
        done();
        matSectionEnd();
    }
    if (matSection("Subsurface scattering", m.subsurface > 0)) {
        auto done = notFor(stylized, "(not used by stylized hair)");
        lSliderFloat("Scatter", &m.subsurface, 0.0f, 1.0f);
        helpMarker("Light spreading under the surface: skin, wax, marble, hair. Softens the light-to-shadow edge\nand tints it with the scatter colour, for every light.");
        lColor3("Scatter colour", m.subsurfaceColor);
        lSliderFloat("Scatter depth", &m.subsurfaceRadius, 0.0f, 1.0f);
        helpMarker("How far the light spreads: small = a crisp edge with a hint of colour, large = waxy and soft.");
        textureSlot(app, m, "Scatter map", TexSubsurface, true, "Where and in what colour light scatters (multiplies the scatter colour; black = none).");
        done();
        matSectionEnd();
    }
    if (matSection("Translucency", m.translucency > 0)) {
        auto done = notFor(stylized, "(not used by stylized hair)");
        lSliderFloat("Translucency", &m.translucency, 0.0f, 1.0f);
        helpMarker("Light passing right through thin parts: ears, fingers, leaves, cloth, back-lit hair.");
        lColor3("Translucency colour", m.translucencyColor);
        float cm = m.translucencyDepth * 100.0f;
        if (lSliderFloat("Translucency depth", &cm, 0.2f, 30.0f, "%.1f cm", ImGuiSliderFlags_Logarithmic)) m.translucencyDepth = cm / 100.0f;
        helpMarker("How thick a part can be and still glow through. Ears ~1-2 cm, a hand ~3 cm, a leaf 0.3 cm.");
        textureSlot(app, m, "Translucency map", TexTranslucency, false, "Where light passes through (white) - a thickness / transmission mask.");
        done();
        matSectionEnd();
    }
    if (matSection("Fuzz", m.sheen > 0)) {
        lSliderFloat("Fuzz", &m.sheen, 0.0f, 1.0f);
        helpMarker("Soft glow at grazing angles from tiny fibres: velvet, cotton, wool, peach fuzz, hair.");
        lColor3("Fuzz colour", m.sheenColor);
        lSliderFloat("Fuzz roughness", &m.sheenRoughness, 0.05f, 1.0f);
        textureSlot(app, m, "Fuzz map", TexSheen, false, "Where the fuzz is (white = fuzzy).");
        matSectionEnd();
    }
    if (matSection("Iridescence (thin film)", m.thinFilm > 0)) {
        auto done = notFor(m.shading != 0, "(Standard model only)");
        lSliderFloat("Iridescence", &m.thinFilm, 0.0f, 1.0f);
        helpMarker("Rainbow colours that shift with the angle: soap bubbles, oil slicks, beetle shells, anodised metal.");
        lSliderFloat("Film thickness", &m.thinFilmThickness, 100.0f, 1200.0f, "%.0f nm");
        lSliderFloat("Film IOR", &m.thinFilmIOR, 1.05f, 2.5f);
        done();
        matSectionEnd();
    }
    if (matSection("Fresnel", m.fresnel > 0)) {
        lSliderFloat("Fresnel", &m.fresnel, 0.0f, 2.0f);
        helpMarker("A glow on the edges that turn away from the camera: stylized shine, velvet, a soft rim on hair.");
        lColor3("Fresnel colour", m.fresnelColor);
        lSliderFloat("Fresnel falloff", &m.fresnelPower, 0.5f, 8.0f);
        matSectionEnd();
    }
    if (matSection("Emission", m.emissiveStrength > 0)) {
        textureSlot(app, m, "Emissive map", TexEmissive, true, "Glowing parts (screens, lights, eyes).");
        lSliderFloat("Emission", &m.emissiveStrength, 0.0f, 10.0f);
        lColor3("Emission colour", m.emissive);
        lCheckbox("Lights nearby objects", &m.emitLight);
        helpMarker("In real time the glow becomes a light at the object's centre. Ray traced lights from the whole surface.");
        matSectionEnd();
    }
    if (matSection("Refraction (glass)", m.transmission > 0)) {
        lSliderFloat("Transmission", &m.transmission, 0.0f, 1.0f);
        helpMarker("Light goes through and bends, like glass, water, gems or a visor. 0 = solid.\nRay traced: real refraction, reflection and caustic-like light. Real time: what's behind is bent and tinted.");
        lSliderFloat("IOR", &m.ior, 1.0f, 2.6f, "%.2f");
        helpMarker("How much it bends light: water 1.33, glass 1.5, plastic 1.45, crystal 2.0, diamond 2.42.");
        lSliderFloat("Dispersion", &m.dispersion, 0.0f, 1.0f);
        helpMarker("Splits light into rainbow colours at the edges (prisms, diamonds). 0 = none.");
        lColor3("Tint", m.glassTint);
        helpMarker("The colour light picks up passing through (white = clear). Roughness frosts the glass.");
        matSectionEnd();
    }
    if (matSection("Transparency", m.opacity < 0.999f || m.alphaCutout || m.doubleSided)) {
        lSliderFloat("Opacity", &m.opacity, 0.0f, 1.0f);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) m.opacity = 1.0f;
        helpMarker("See-through without a map: glass, visors, ghosts. 1 = solid. Right-click: solid.");
        lCheckbox("Alpha cutout", &m.alphaCutout);
        helpMarker("For hair cards, lashes, leaves: see-through where the alpha / opacity map is dark.");
        if (m.alphaCutout || m.opacity < 0.999f || stylized) textureSlot(app, m, "Opacity map", TexOpacity, false, "Alpha map (white = solid). Without one, cut-outs use the base colour map's alpha.");
        if (m.alphaCutout || stylized) {
            lSliderFloat("Threshold", &m.alphaThreshold, 0.05f, 0.95f);
            lCheckbox("Soft edges (alpha to coverage)", &m.alphaToCoverage);
            helpMarker("Uses anti-aliasing to soften cut edges - much nicer hair. Needs Anti-aliasing 2x or more.");
        }
        lCheckbox("Double sided", &m.doubleSided);
        matSectionEnd();
    }

    // Ink lines of the objects wearing this material (the same per-object settings as the Outliner's Details)
    if (matSection("Outline (ink lines)")) {
        Scene& sc = app.scene;
        const int mi = (int)(&m - sc.materials.data());
        std::vector<int> users;
        for (size_t i = 0; i < sc.meshes.size(); i++) {
            if (sc.meshes[i].deleted) continue;
            for (const MeshPart& p : sc.meshes[i].parts) if (p.material == mi) { users.push_back((int)i); break; }
        }
        RenderSettings& rs = app.settings;
        const bool linesOn = rs.outline && (rs.mode == 1 || rs.outlineEverywhere);
        if (users.empty()) ImGui::TextDisabled("No object uses this material.");
        else {
            Mesh& first = sc.meshes[users[0]];
            std::string who = first.name;
            for (size_t k = 1; k < users.size() && k < 4; k++) who += ", " + sc.meshes[users[k]].name;
            if (users.size() > 4) who += ", ...";
            ImGui::TextDisabled("On: %s", who.c_str());
            int mode = first.outlineMode;
            float col[3] = { first.outlineColor[0], first.outlineColor[1], first.outlineColor[2] };
            float width = first.outlineWidth;
            const char* om[] = { "Like the rest", "None", "Its own" };
            bool changed = lCombo("Outline", &mode, om, 3);
            helpMarker("Ink line around the objects wearing this material: the scene's line (Visuals > Outlines), none,\nor their own colour and width. Also in the Outliner's Details, per object.");
            if (mode == 2) {
                changed |= lColor3("Line colour", col);
                changed |= lSliderFloat("Line width", &width, 0.0f, 4.0f, "%.2fx");
            }
            if (changed)
                for (int u : users) {
                    Mesh& me = sc.meshes[u];
                    me.outlineMode = mode; me.outlineWidth = width;
                    for (int c = 0; c < 3; c++) me.outlineColor[c] = col[c];
                }
            if (!linesOn) {
                ImGui::TextDisabled("Outlines are off for this renderer.");
                ImGui::SameLine();
                if (ImGui::SmallButton("Turn on")) { rs.outline = true; rs.outlineEverywhere = true; }
            }
        }
        matSectionEnd();
    }
}

// Removes a material; every part that used it moves to a neighbouring one.
static void deleteMaterial(App& app, int mi) {
    Scene& sc = app.scene;
    if (mi < 0 || mi >= (int)sc.materials.size() || sc.materials.size() < 2) return;
    const int replacement = mi == 0 ? 0 : mi - 1;   // index after the erase
    sc.materials.erase(sc.materials.begin() + mi);
    for (Mesh& m : sc.meshes) {
        for (MeshPart& p : m.parts) { if (p.material == mi) p.material = replacement; else if (p.material > mi) p.material--; }
        for (MeshPart& p : m.baseParts) { if (p.material == mi) p.material = replacement; else if (p.material > mi) p.material--; }
    }
    if (mi < (int)app.thumbs.size()) { app.thumbs[mi].release(); app.thumbs.erase(app.thumbs.begin() + mi); app.thumbKeys.erase(app.thumbKeys.begin() + mi); }
    if (app.selMaterial == mi) app.selMaterial = -1; else if (app.selMaterial > mi) app.selMaterial--;
    app.undoStack.clear(); app.redoStack.clear(); app.undoValid = false;   // the material list changed shape
    app.renderer.invalidateRayTracing();
}
static void materialsWindow(App& app) {
    if (!app.showMaterials) return;
    if (!ImGui::Begin(IL(IC_COLOR, "Materials###materials"), &app.showMaterials)) { ImGui::End(); return; }
    Scene& sc = app.scene;
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    if (app.selMaterial >= (int)sc.materials.size()) app.selMaterial = -1;

    // Material balls
    if (app.thumbs.size() < sc.materials.size()) { app.thumbs.resize(sc.materials.size()); app.thumbKeys.resize(sc.materials.size(), 0); }
    const float ball = 64.0f * dpi;
    const int px = (int)ball;
    int rendered = 0;
    float avail = ImGui::GetContentRegionAvail().x;
    int perRow = std::max(1, (int)(avail / (ball + 8 * dpi)));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kSectionBody);
    float rows = (float)((sc.materials.size() + perRow - 1) / perRow);
    float gridH = std::min(rows, 2.6f) * (ball + ImGui::GetTextLineHeightWithSpacing() + 10 * dpi) + 8 * dpi;
    ImGui::BeginChild("##balls", ImVec2(0, gridH), ImGuiChildFlags_ResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    for (size_t i = 0; i < sc.materials.size(); i++) {
        uint64_t key = materialKey(sc.materials[i], app.settings, sc.textures.size());
        if ((app.thumbKeys[i] != key || !app.thumbs[i].colorSRV) && rendered < 3) {
            app.renderer.ensureTarget(app.thumbs[i], px, px, 4);
            if (app.renderer.renderMaterialBall(app.thumbs[i], sc, (int)i, app.settings)) app.thumbKeys[i] = key;
            rendered++;
        }
        ImGui::PushID((int)i);
        ImGui::BeginGroup();
        bool sel = app.selMaterial == (int)i;
        ImVec2 p = ImGui::GetCursorScreenPos();
        if (app.thumbs[i].colorSRV) ImGui::Image((ImTextureID)(intptr_t)app.thumbs[i].colorSRV, ImVec2(ball, ball));
        else ImGui::Dummy(ImVec2(ball, ball));
        if (ImGui::IsItemClicked()) app.selMaterial = (int)i;
        if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {   // drag onto a mesh in the viewport / Outliner
            int mi = (int)i;
            ImGui::SetDragDropPayload("STAGER_MAT", &mi, sizeof(mi));
            if (app.thumbs[i].colorSRV) ImGui::Image((ImTextureID)(intptr_t)app.thumbs[i].colorSRV, ImVec2(ball * 0.6f, ball * 0.6f));
            ImGui::TextUnformatted(sc.materials[i].name.c_str());
            ImGui::TextDisabled("Drop on a mesh: the part under the mouse\n(Shift: the whole mesh)");
            ImGui::EndDragDropSource();
        }
        if (sel) ImGui::GetWindowDrawList()->AddRect(p, ImVec2(p.x + ball, p.y + ball), IM_COL32(255, 158, 28, 255), 4.0f, 0, 2.0f);
        {   // an x in the corner deletes the material (on hover)
            ImVec2 mp = ImGui::GetIO().MousePos;
            bool over = mp.x >= p.x && mp.y >= p.y && mp.x < p.x + ball && mp.y < p.y + ball;
            if (over && sc.materials.size() > 1) {
                const float r = 8.0f * dpi;
                ImVec2 c(p.x + ball - r - 2, p.y + r + 2);
                bool hot = (mp.x - c.x) * (mp.x - c.x) + (mp.y - c.y) * (mp.y - c.y) < r * r;
                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddCircleFilled(c, r, hot ? IM_COL32(220, 60, 50, 255) : IM_COL32(30, 30, 32, 220));
                float k = r * 0.4f;
                dl->AddLine(ImVec2(c.x - k, c.y - k), ImVec2(c.x + k, c.y + k), IM_COL32(255, 255, 255, 255), 1.5f);
                dl->AddLine(ImVec2(c.x - k, c.y + k), ImVec2(c.x + k, c.y - k), IM_COL32(255, 255, 255, 255), 1.5f);
                if (hot) ImGui::SetTooltip("Delete this material (meshes using it get the first other one)");
                if (hot && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) g_deleteMaterial = (int)i;
            }
        }
        std::string n = sc.materials[i].name.empty() ? "(unnamed)" : sc.materials[i].name;
        if (ImGui::CalcTextSize(n.c_str()).x > ball) { while (n.size() > 3 && ImGui::CalcTextSize((n + "..").c_str()).x > ball) n.pop_back(); n += ".."; }
        if (sel) ImGui::TextUnformatted(n.c_str()); else ImGui::TextDisabled("%s", n.c_str());
        ImGui::EndGroup();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", sc.materials[i].name.c_str());
        ImGui::PopID();
        if ((i + 1) % perRow != 0 && i + 1 < sc.materials.size()) ImGui::SameLine(0, 8 * dpi);
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    if (g_deleteMaterial >= 0) { deleteMaterial(app, g_deleteMaterial); g_deleteMaterial = -1; }

    // The selected object's slots
    if (app.selKind == App::SelMesh && app.selIndex >= 0) {
        Mesh& mesh = sc.meshes[app.selIndex];
        if (beginSection("Selected object")) {
            ImGui::TextDisabled("%s", mesh.name.c_str());
            for (size_t pi = 0; pi < mesh.parts.size(); pi++) {
                MeshPart& part = mesh.parts[pi];
                ImGui::PushID((int)pi);
                char label[32];
                snprintf(label, sizeof(label), "Slot %zu", pi + 1);
                leftLabel(label);
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("New").x - ImGui::GetStyle().FramePadding.x * 2 - ImGui::GetStyle().ItemSpacing.x);
                if (ImGui::BeginCombo("##slot", sc.materials[part.material].name.c_str())) {
                    for (int mi = 0; mi < (int)sc.materials.size(); mi++) {
                        ImGui::PushID(mi);
                        if (ImGui::Selectable(sc.materials[mi].name.c_str(), part.material == mi)) { part.material = mi; app.selMaterial = mi; }
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
                g_labelPending = false;
                ImGui::SameLine();
                if (ImGui::Button("New")) {
                    Material copy = sc.materials[part.material];
                    copy.name = mesh.name + " material " + std::to_string(sc.materials.size() + 1);
                    sc.materials.push_back(copy);
                    part.material = (int)sc.materials.size() - 1;
                    app.selMaterial = part.material;
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Give this slot its own copy of the material.");
                ImGui::PopID();
            }
            endSection();
        }
    }

    if (app.selMaterial < 0) {
        ImGui::TextDisabled("Click a material ball (or an object in the viewport) to edit it.");
    } else {
        Material& m = sc.materials[app.selMaterial];
        std::string title = "Edit: " + (m.name.empty() ? std::string("(unnamed)") : m.name) + "###editmat";
        if (beginSection(title.c_str())) {
            char buf[128];
            snprintf(buf, sizeof(buf), "%s", m.name.c_str());
            if (lInputText("Name", buf, sizeof(buf))) m.name = buf;
            materialEditor(app, m);
            endSection();
        }
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// Top toolbar: the most-used actions as icons
// ---------------------------------------------------------------------------
// The main toolbar's buttons that matter for modeling: the shelf shows these (it replaces the toolbar there)
static void toolbarModelExtras(App& app, float s) {
    RenderSettings& rs = app.settings;
    if (iconButton("##piv", Icon_pivot, app.pivotMode, "Edit pivot (D)|While on, the gizmo moves the pivot instead of the object - like holding D in Maya.", s)) app.pivotMode = !app.pivotMode;
    ImGui::SameLine();
    if (iconButton("##sng", Icon_snap_grid, app.snapGrid, "Snap to grid (X)|Moves jump in grid steps and rotations in 15-degree steps. Right-click: the step.", s)) app.snapGrid = !app.snapGrid;
    if (ImGui::BeginPopupContextItem("##snapstep2")) { ImGui::SetNextItemWidth(120 * ImGui::GetStyle().FontScaleDpi); ImGui::SliderFloat("Grid step", &app.snapStep, 0.01f, 1.0f, "%.2f m"); ImGui::EndPopup(); }
    ImGui::SameLine();
    if (iconButton("##snv", Icon_snap_vertex, app.snapVertex, "Snap to vertex (V)|While moving, the selection jumps to the vertex nearest the mouse.", s)) app.snapVertex = !app.snapVertex;
    toolbarSeparator();
    if (iconButton("##wire", Icon_wireframe, rs.wireframe > 0, "Wireframe|Click to cycle: off, wire on shaded, wire only.", s)) rs.wireframe = (rs.wireframe + 1) % 3;
    ImGui::SameLine();
    {
        const bool meshSel = app.selKind == App::SelMesh;
        int level = 0;
        for (const Mesh& m : app.scene.meshes) level = std::max(level, m.subdivLevel);
        if (meshSel) level = app.scene.meshes[app.selIndex].subdivLevel;
        if (iconButton("##subd", Icon_subdivide, level > 0, "Smooth preview (3)|Click: one level smoother (the selected mesh, or all). Right-click: one level back.", s)) {
            if (meshSel) { Mesh& m = app.scene.meshes[app.selIndex]; m.subdivLevel = (m.subdivLevel + 1) % 3; }
            else { int l = (level + 1) % 3; for (Mesh& m : app.scene.meshes) m.subdivLevel = l; }
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            if (meshSel) { Mesh& m = app.scene.meshes[app.selIndex]; m.subdivLevel = std::max(0, m.subdivLevel - 1); }
            else for (Mesh& m : app.scene.meshes) m.subdivLevel = std::max(0, level - 1);
        }
    }
    ImGui::SameLine();
    if (iconButton("##grd", Icon_grid, rs.grid, "Helper grid (G)", s)) rs.grid = !rs.grid;
    ImGui::SameLine();
    if (iconButton("##rt", Icon_raytrace, rs.rayTraced, "Ray traced|Path-traced lighting. (The UV checker shows in real-time only.)", s)) setRayTraced(app, !rs.rayTraced);
    toolbarSeparator();
    if (iconButton("##undo", Icon_undo, false, "Undo (Ctrl+Z)", s)) undo(app);
    ImGui::SameLine();
    if (iconButton("##redo", Icon_redo, false, "Redo (Ctrl+Y)", s)) redo(app);
}
static void mainToolbar(App& app) {
    if (g_workspace == 1 || g_workspace == 3) return;   // (Modeling / Texturing: the shelf has these buttons)
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    const float h = 34.0f * dpi;
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6 * dpi, 2 * dpi));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2 * dpi, 2 * dpi));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.17f, 0.17f, 0.17f, 1));
    if (ImGui::BeginViewportSideBar("##toolbar", ImGui::GetMainViewport(), ImGuiDir_Up, h, flags)) {
        const float s = 22.0f * dpi;
        RenderSettings& rs = app.settings;
        if (iconButton("##sel", Icon_select, app.gizmoOp == 3, "Select (Q)|Click objects in the viewport to select them, without showing a move / rotate / scale gizmo.", s)) app.gizmoOp = 3;
        ImGui::SameLine();
        if (iconButton("##mov", Icon_move, app.gizmoOp == 0, "Move (W)|Drag the arrows to move along one axis, the squares for two axes, or the centre to move freely. Hold X to snap to the grid, V to snap to a vertex, D to move the pivot.", s)) app.gizmoOp = 0;
        ImGui::SameLine();
        if (iconButton("##rot", Icon_rotate, app.gizmoOp == 1, "Rotate (E)|Drag a ring to spin the selection around that axis. Lights point where the blue (Z) axis points. Hold X for 15-degree steps.", s)) app.gizmoOp = 1;
        ImGui::SameLine();
        if (iconButton("##scl", Icon_scale, app.gizmoOp == 2, "Scale (R)|Drag a handle to scale along one axis, or the centre to scale evenly.", s)) app.gizmoOp = 2;
        toolbarSeparator();
        if (iconButton("##piv", Icon_pivot, app.pivotMode, "Edit pivot (D)|While on, the gizmo moves the pivot instead of the object - like holding D in Maya. Toggle here or hold D.", s)) app.pivotMode = !app.pivotMode;
        ImGui::SameLine();
        if (iconButton("##sng", Icon_snap_grid, app.snapGrid, "Snap to grid (X)|Moves jump in grid steps and rotations in 15-degree steps. Toggle here or hold X. The step size is in Edit > Preferences (or right-click this button).", s)) app.snapGrid = !app.snapGrid;
        if (ImGui::BeginPopupContextItem("##snapstep")) { ImGui::SetNextItemWidth(120 * dpi); ImGui::SliderFloat("Grid step", &app.snapStep, 0.01f, 1.0f, "%.2f m"); ImGui::EndPopup(); }
        ImGui::SameLine();
        if (iconButton("##snv", Icon_snap_vertex, app.snapVertex, "Snap to vertex (V)|While moving, the selection jumps to the mesh vertex nearest the mouse - like holding V in Maya.", s)) app.snapVertex = !app.snapVertex;
        toolbarSeparator();
        if (iconButton("##impc", Icon_import_character, false, "Import|Bring in an FBX or OBJ: the model, skeleton, materials, textures and any animation in it. If the scene already has something, you choose: add it as another object, or replace the character.", s)) importDialog(app);
        ImGui::SameLine();
        if (iconButton("##impa", Icon_import_animation, false, "Import animation|Add animation from another FBX onto the current skeleton (matched by joint names, Mixamo prefixes handled). Each file becomes a clip in the Timeline.", s)) importAnimationDialog(app);
        toolbarSeparator();
        if (iconButton("##addl", Icon_light, false, "Add light|Point, spot, sun or area light, or an HDRI sky image. Up to 8 lights; move and aim them with the gizmo.", s)) ImGui::OpenPopup("##tbLight");
        if (ImGui::BeginPopup("##tbLight")) {
            if (ImGui::MenuItem("Point")) addLight(app, LightOmni);
            if (ImGui::MenuItem("Spot")) addLight(app, LightSpot);
            if (ImGui::MenuItem("Sun (directional)")) addLight(app, LightDirectional);
            if (ImGui::MenuItem("Area (soft panel)")) addLight(app, LightArea);
            ImGui::Separator();
            if (ImGui::MenuItem("Sky (HDRI image)...")) hdriDialog(app);
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        if (iconButton("##addc", Icon_camera, false, "Add camera|Saves the current view as a camera you can look through again later (Outliner > Cameras).", s)) addCameraFromView(app);
        ImGui::SameLine();
        if (iconButton("##addco", Icon_collider, false, "Add collider|A sphere or capsule that cloth and hair bump into. Move it with the gizmo; the simulation reacts live.", s)) ImGui::OpenPopup("##tbCol");
        if (ImGui::BeginPopup("##tbCol")) {
            if (ImGui::MenuItem("Sphere")) addCollider(app, 0);
            if (ImGui::MenuItem("Capsule")) addCollider(app, 1);
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        if (iconButton("##snap", Icon_snapshot, false, "Snapshot pose (Shift+S)|Freezes a copy of the character in its current pose (cloth included) so you can line poses up side by side.", s)) takeSnapshot(app);
        toolbarSeparator();
        if (iconButton("##wire", Icon_wireframe, rs.wireframe > 0, "Wireframe|Click to cycle: off, wire on top of the shaded model, wire only. Colour, opacity and whether it shows in renders are in View > Visuals > Wireframe.", s)) rs.wireframe = (rs.wireframe + 1) % 3;
        ImGui::SameLine();
        {
            bool meshSel = app.selKind == App::SelMesh;
            int level = 0;
            for (const Mesh& m : app.scene.meshes) level = std::max(level, m.subdivLevel);
            if (meshSel) level = app.scene.meshes[app.selIndex].subdivLevel;
            if (iconButton("##subd", Icon_subdivide, level > 0, meshSel ? "Subdivide selected mesh|Smooths the selected mesh (smooth preview: off, smooth, smoother). Click: one level smoother. Right-click: one level back." :
                                                                         "Subdivide all meshes|Smooths every mesh (smooth preview: off, smooth, smoother). Click: one level smoother. Right-click: one level back. Select a mesh to do just that one.", s)) {
                if (meshSel) { Mesh& m = app.scene.meshes[app.selIndex]; m.subdivLevel = (m.subdivLevel + 1) % 3; }
                else { int l = (level + 1) % 3; for (Mesh& m : app.scene.meshes) m.subdivLevel = l; }
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                if (meshSel) { Mesh& m = app.scene.meshes[app.selIndex]; m.subdivLevel = std::max(0, m.subdivLevel - 1); }
                else for (Mesh& m : app.scene.meshes) m.subdivLevel = std::max(0, level - 1);
            }
        }
        ImGui::SameLine();
        if (iconButton("##jnt", Icon_joints, rs.showJoints, "Joints (J)|Show the skeleton's joints and bones over the model.", s)) rs.showJoints = !rs.showJoints;
        ImGui::SameLine();
        if (iconButton("##grd", Icon_grid, rs.grid, "Helper grid (G)|The floor grid in the viewport (never rendered). Opacity and how far it reaches are in Edit > Preferences.", s)) rs.grid = !rs.grid;
        ImGui::SameLine();
        if (iconButton("##frm", Icon_frame, false, "Frame (F)|Moves the camera so the whole model fills the view.", s)) frameCamera(app);
        toolbarSeparator();
        if (iconButton("##rt", Icon_raytrace, rs.rayTraced, "Ray traced|Path-traced lighting with real shadows, bounce light and reflections. The image refines while nothing moves; heavy on integrated GPUs.", s)) setRayTraced(app, !rs.rayTraced);
        toolbarSeparator();
        if (iconButton("##rmp4", Icon_render_video, false, app.outputFormat == 1 ? "Render frames|Renders the animation as numbered PNG frames, using the Render panel settings." : "Render MP4|Renders the animation (or a turntable) to an MP4 video, using the Render panel settings.", s) && !app.job.active) startExport(app, false);
        ImGui::SameLine();
        if (iconButton("##shot", Icon_screenshot, false, "Render still|Renders the current view as a PNG at the size and quality set in the Render panel.", s)) startExport(app, true);
        toolbarSeparator();
        if (iconButton("##undo", Icon_undo, false, "Undo (Ctrl+Z)|Steps back through your changes to settings, transforms and materials.", s)) undo(app);
        ImGui::SameLine();
        if (iconButton("##redo", Icon_redo, false, "Redo (Ctrl+Y)|Re-applies a change you undid (also Ctrl+Shift+Z).", s)) redo(app);
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

// Playback range (Maya's range slider): frames the timeline plays / loops, inside the clip
static int playStartFrame(const App& app) {
    int first = frameOf(app, app.scene.timeBegin()), last = frameOf(app, app.scene.timeEnd());
    return app.playStart < 0 ? first : std::clamp(app.playStart, first, last);
}
static int playEndFrame(const App& app) {
    int first = frameOf(app, app.scene.timeBegin()), last = frameOf(app, app.scene.timeEnd());
    return app.playEnd < 0 ? last : std::clamp(app.playEnd, playStartFrame(app), last);
}
// Change the scene frame rate; keeps the current moment and range (in seconds)
static bool g_keepFrames = false;   // fps change: keep frame numbers (re-times the motion) vs keep timing
static void setSceneFps(App& app, double fps) {
    Scene& sc = app.scene;
    const double old = sc.fps;
    const double frameNow = app.time * old;
    // Keep frame numbers: frame 24 stays frame 24, so the motion plays faster / slower (Maya's
    // "keep keys at current frames"). Keep timing: same speed, more or fewer frames per second.
    sc.timeScale = (g_keepFrames && fps > 0) ? fps / sc.nativeFps() : 1.0;
    double ps = app.playStart >= 0 ? app.playStart / old : -1, pe = app.playEnd >= 0 ? app.playEnd / old : -1;
    sc.fpsOverride = fps;
    if (sc.currentClip >= 0) sc.selectClip(sc.currentClip);
    else sc.fps = fps > 0 ? fps : sc.fps;
    const double nf = sc.fps;
    if (g_keepFrames) {
        app.time = frameNow / nf;   // same frame, same range numbers
    } else {
        app.playStart = ps >= 0 ? (int)std::lround(ps * nf) : -1;
        app.playEnd = pe >= 0 ? (int)std::lround(pe * nf) : -1;
        app.exportStart = (int)std::lround(app.exportStart / old * nf);
        app.exportEnd = (int)std::lround(app.exportEnd / old * nf);
    }
    clearSimCache(app);
    app.timeJumped = true;
}

// The time slider: a ruler with a tick per frame (fewer when zoomed out), numbers, the current
// frame marker, the playback range and cached simulation frames. Click or drag to scrub.
static bool timeRuler(App& app, int first, int last, int& frame, float width, float height) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##ruler", ImVec2(width, height));
    const bool active = ImGui::IsItemActive(), hovered = ImGui::IsItemHovered();
    ImVec2 p1(p0.x + width, p0.y + height);
    const float pad = ImGui::GetFontSize() * 0.6f;
    const float x0 = p0.x + pad, x1 = p1.x - pad;
    const int span = std::max(1, last - first);
    auto xOf = [&](double f) { return x0 + (float)((f - first) / span) * (x1 - x0); };
    dl->AddRectFilled(p0, p1, IM_COL32(38, 38, 40, 255), 3.0f);
    // playback range shaded lighter
    int rs = playStartFrame(app), re = playEndFrame(app);
    dl->AddRectFilled(ImVec2(xOf(rs - 0.5) < x0 ? x0 : xOf(rs - 0.5), p0.y), ImVec2(std::min(x1, xOf(re + 0.5)), p1.y), IM_COL32(52, 52, 56, 255));
    // tick spacing: at least ~7 px apart; numbers at least ~44 px apart
    const float pxPerFrame = (x1 - x0) / span;
    static const int steps[] = { 1, 2, 5, 10, 20, 25, 50, 100, 200, 250, 500, 1000, 2000, 5000 };
    int tick = 1, label = 1;
    for (int st : steps) { tick = st; if (st * pxPerFrame >= 7.0f) break; }
    for (int st : steps) { label = st; if (st * pxPerFrame >= 44.0f && st % tick == 0) break; }
    ImU32 tc = IM_COL32(120, 120, 126, 255), lc = IM_COL32(175, 175, 180, 255);
    int startTick = (int)std::ceil(first / (double)tick) * tick;
    for (int f = startTick; f <= last; f += tick) {
        float x = xOf(f);
        bool major = f % label == 0;
        dl->AddLine(ImVec2(x, p1.y - (major ? height * 0.45f : height * 0.22f)), ImVec2(x, p1.y), major ? lc : tc, 1.0f);
        if (major) {
            char buf[16]; snprintf(buf, sizeof(buf), "%d", f);
            dl->AddText(ImVec2(x + 3, p0.y + 1), lc, buf);
        }
    }
    // cached simulation frames
    for (auto& kv : app.simCache.frames) {
        if (kv.first < first || kv.first > last) continue;
        dl->AddRectFilled(ImVec2(std::max(x0, xOf(kv.first - 0.5)), p1.y - 3), ImVec2(std::min(x1, xOf(kv.first + 0.5)), p1.y), IM_COL32(90, 200, 110, 220));
    }
    // keys of the selected object (Follow a joint): red ticks, like Maya's
    if (app.selKind == App::SelMesh && app.selIndex >= 0 && app.selIndex < (int)app.scene.meshes.size())
        for (const Mesh::AttachKey& k : app.scene.meshes[app.selIndex].attachKeys) {
            if (k.frame < first || k.frame > last) continue;
            float kx = xOf(k.frame);
            dl->AddRectFilled(ImVec2(kx - std::max(1.0f, pxPerFrame * 0.2f), p0.y + height * 0.35f), ImVec2(kx + std::max(1.0f, pxPerFrame * 0.2f), p1.y), IM_COL32(230, 60, 60, 230));
        }
    {   // keyed attributes of the selection (nothing selected: the camera)
        const std::string obj = selChanObject(app) + ".";
        std::set<int> frames;
        for (auto& kv : app.curves)
            if (kv.first.compare(0, obj.size(), obj) == 0) for (const Key& k : kv.second.keys) frames.insert((int)std::lround(k.t * app.scene.fps));
        for (int f : frames) {
            if (f < first || f > last) continue;
            float kx = xOf(f);
            dl->AddRectFilled(ImVec2(kx - std::max(1.0f, pxPerFrame * 0.2f), p0.y + height * 0.35f), ImVec2(kx + std::max(1.0f, pxPerFrame * 0.2f), p1.y), IM_COL32(230, 60, 60, 230));
        }
    }
    // camera cuts: a cyan marker with the camera's name at each cut
    if (!app.cuts.empty()) {
        const ImU32 cc = app.useCuts ? IM_COL32(80, 200, 230, 255) : IM_COL32(80, 120, 140, 200);
        for (const App::Cut& c : app.cuts) {
            if (c.frame < first || c.frame > last) continue;
            float x = xOf(c.frame);
            dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), cc, 2.0f);
            dl->AddTriangleFilled(ImVec2(x, p0.y), ImVec2(x + 7, p0.y), ImVec2(x, p0.y + 7), cc);
            std::string nm = c.cam >= 1000 ? (c.cam - 1000 < (int)app.scene.cameras.size() ? app.scene.cameras[c.cam - 1000].name : std::string("?"))
                           : c.cam >= 0 ? (c.cam < (int)app.userCameras.size() ? app.userCameras[c.cam].name : std::string("?")) : std::string("Persp");
            dl->AddText(ImVec2(x + 4, p0.y + height * 0.42f), cc, nm.c_str());
        }
    }
    // current frame: a block one frame wide (like Maya) with its number
    const ImU32 cur = IM_COL32(255, 160, 40, 255);
    float cx = xOf(frame);
    float hw = std::max(1.5f, pxPerFrame * 0.5f);
    dl->AddRectFilled(ImVec2(cx - hw, p0.y), ImVec2(cx + hw, p1.y), IM_COL32(255, 160, 40, 110));
    dl->AddLine(ImVec2(cx, p0.y), ImVec2(cx, p1.y), cur, 2.0f);
    {
        char buf[16]; snprintf(buf, sizeof(buf), "%d", frame);
        ImVec2 ts = ImGui::CalcTextSize(buf);
        float bx = std::clamp(cx + 4, p0.x, p1.x - ts.x - 6);
        dl->AddRectFilled(ImVec2(bx, p1.y - ts.y - 2), ImVec2(bx + ts.x + 6, p1.y), cur, 2.0f);
        dl->AddText(ImVec2(bx + 3, p1.y - ts.y - 1), IM_COL32(20, 20, 20, 255), buf);
    }
    if (hovered && !active) {
        int hf = (int)std::lround(first + (ImGui::GetIO().MousePos.x - x0) / (x1 - x0) * span);
        ImGui::SetTooltip("Frame %d  (%.2f s)%s", std::clamp(hf, first, last), std::clamp(hf, first, last) / app.scene.fps,
                          app.simCache.frames.count(hf) ? "\nCached simulation" : "");
    }
    if (active) {
        int nf = (int)std::lround(first + (ImGui::GetIO().MousePos.x - x0) / (x1 - x0) * span);
        nf = std::clamp(nf, first, last);
        if (nf != frame) { frame = nf; return true; }
        return ImGui::IsItemActivated();
    }
    return false;
}

// The range slider: drag the ends (or the middle) to set which frames play
static void rangeBar(App& app, int first, int last, float width, float height) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##range", ImVec2(width, height));
    static int dragMode = 0, grabFrame = 0, grabS = 0, grabE = 0;   // 1 start, 2 end, 3 both
    const float pad = 6.0f, x0 = p0.x + pad, x1 = p0.x + width - pad;
    const int span = std::max(1, last - first);
    auto xOf = [&](double f) { return x0 + (float)((f - first) / span) * (x1 - x0); };
    auto fAt = [&](float x) { return std::clamp((int)std::lround(first + (x - x0) / (x1 - x0) * span), first, last); };
    int s = playStartFrame(app), e = playEndFrame(app);
    float xs = xOf(s), xe = xOf(e);
    ImVec2 m = ImGui::GetIO().MousePos;
    if (ImGui::IsItemActivated()) {
        dragMode = std::fabs(m.x - xs) < 7 ? 1 : std::fabs(m.x - xe) < 7 ? 2 : (m.x > xs && m.x < xe) ? 3 : 0;
        grabFrame = fAt(m.x); grabS = s; grabE = e;
    }
    if (ImGui::IsItemActive() && dragMode) {
        int f = fAt(m.x);
        if (dragMode == 1) app.playStart = std::min(f, e);
        else if (dragMode == 2) app.playEnd = std::max(f, s);
        else {
            int d = std::clamp(f - grabFrame, first - grabS, last - grabE);
            app.playStart = grabS + d; app.playEnd = grabE + d;
        }
    }
    if (!ImGui::IsItemActive()) dragMode = 0;
    float cy = p0.y + height * 0.5f;
    dl->AddRectFilled(ImVec2(x0, cy - 3), ImVec2(x1, cy + 3), IM_COL32(45, 45, 48, 255), 3.0f);
    dl->AddRectFilled(ImVec2(xs, p0.y + 2), ImVec2(xe, p0.y + height - 2), IM_COL32(95, 95, 102, 255), 4.0f);
    dl->AddRectFilled(ImVec2(xs - 3, p0.y + 1), ImVec2(xs + 3, p0.y + height - 1), IM_COL32(200, 200, 205, 255), 2.0f);
    dl->AddRectFilled(ImVec2(xe - 3, p0.y + 1), ImVec2(xe + 3, p0.y + height - 1), IM_COL32(200, 200, 205, 255), 2.0f);
    float cx = xOf(frameOf(app, app.time));
    dl->AddLine(ImVec2(cx, p0.y), ImVec2(cx, p0.y + height), IM_COL32(255, 160, 40, 200), 1.0f);
    if (ImGui::IsItemHovered() && !ImGui::IsItemActive())
        ImGui::SetTooltip("Playback range %d - %d\nDrag the ends to change it, the middle to slide it. Double-click: whole clip.", s, e);
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { app.playStart = app.playEnd = -1; }
}

// Small curve pictures for the tangent types (Maya's key icons)
static bool tangentIcon(const char* id, int type, const char* tip) {
    const float s = ImGui::GetFrameHeight();
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool pressed = ImGui::InvisibleButton(id, ImVec2(s * 1.25f, s));
    const bool hov = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + s * 1.25f, p.y + s), hov ? IM_COL32(80, 82, 90, 255) : IM_COL32(52, 54, 60, 255), 3.0f);
    const float x0 = p.x + 4, x1 = p.x + s * 1.25f - 4, y0 = p.y + s - 5, y1 = p.y + 5;
    std::vector<ImVec2> pts;
    for (int k = 0; k <= 16; k++) {
        float t = k / 16.0f, v;
        switch (type) {
        case TanLinear: v = t; break;
        case TanStep: v = t < 0.999f ? 0.0f : 1.0f; break;
        case TanFlat: v = t * t * (3 - 2 * t); break;
        case TanFree: v = t < 0.5f ? 2 * t * t * 1.1f : 1 - 2 * (1 - t) * (1 - t) * 0.9f; break;
        default: v = 0.5f - 0.5f * std::cos(t * 3.14159265f) * 0.92f + t * 0.04f; break;   // auto
        }
        pts.push_back(ImVec2(x0 + (x1 - x0) * t, y0 + (y1 - y0) * v));
    }
    if (type == TanStep) { pts = { ImVec2(x0, y0), ImVec2(x1 - 1, y0), ImVec2(x1 - 1, y1), ImVec2(x1, y1) }; }
    dl->AddPolyline(pts.data(), (int)pts.size(), IM_COL32(120, 200, 255, 255), 0, 1.8f);
    dl->AddRectFilled(ImVec2(x0 - 2, y0 - 2), ImVec2(x0 + 2, y0 + 2), IM_COL32(240, 240, 240, 255));
    dl->AddRectFilled(ImVec2(x1 - 2, y1 - 2), ImVec2(x1 + 2, y1 + 2), IM_COL32(240, 240, 240, 255));
    if (hov) ImGui::SetTooltip("%s", tip);
    return pressed;
}
// Sets the tangent type: on the Graph Editor's selected keys, else on the selection's keys at this frame
static void setTangents(App& app, uint8_t type) {
    bool any = false;
    for (auto& kv : app.curves) for (Key& k : kv.second.keys) if (k.selected) { k.tangent = type; any = true; }
    if (!any) {
        const std::string obj = selChanObject(app) + ".";
        const double t = keyFrameTime(app, app.time);
        for (auto& kv : app.curves) if (kv.first.compare(0, obj.size(), obj) == 0) { int i = kv.second.find(t); if (i >= 0) { kv.second.keys[i].tangent = type; any = true; } }
    }
    for (auto& kv : app.curves) kv.second.update();
    g_keyDirty = true; app.timeJumped = true;
    showToast(app, any ? "Tangents set" : "No key here (select keys in the Graph Editor, or go to a key)");
}
static void keyToolbar(App& app) {
    if (ImGui::Button("Key")) keyObject(app, selChanObject(app), -1);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Key the selection at this frame (S).\nNothing selected: keys the camera. Shift+W / E / R: only move / turn / scale.\n, and . jump to the previous / next key.");
    ImGui::SameLine();
    {
        const bool on = app.autoKey;
        if (on) { ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.16f, 0.14f, 1)); ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.22f, 0.2f, 1)); }
        if (ImGui::Button("Auto key")) app.autoKey = !app.autoKey;
        if (on) ImGui::PopStyleColor(2);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("On (red): changing something that already has keys keys it at the current frame.\nOff: a change holds until you go to another frame.");
    }
    ImGui::SameLine(0, ImGui::GetFontSize());
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Tangents");
    struct T { uint8_t t; const char* tip; } tans[] = {
        { TanAuto, "Auto: smooth, never overshoots" }, { TanFree, "Spline: smooth, keeps the handles you drag" },
        { TanLinear, "Linear: straight lines" }, { TanFlat, "Flat: eases in and out" }, { TanStep, "Stepped: holds until the next key (blocking)" } };
    for (int i = 0; i < 5; i++) {
        ImGui::SameLine();
        char id[16]; snprintf(id, sizeof(id), "##tan%d", i);
        if (tangentIcon(id, tans[i].t, tans[i].tip)) setTangents(app, tans[i].t);
    }
    ImGui::SameLine(0, ImGui::GetFontSize());
    if (ImGui::Button(app.showGraph ? "Graph Editor (open)" : "Graph Editor")) app.showGraph = !app.showGraph;
    ImGui::SameLine();
    if (ImGui::Button(app.cuts.empty() ? "Camera cuts" : app.useCuts ? "Camera cuts (on)" : "Camera cuts (off)")) ImGui::OpenPopup("##cuts");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Switch between cameras over the shot (Unreal's Camera Cuts track): from frame X look through camera Y.");
    if (ImGui::BeginPopup("##cuts")) {
        const double fps = std::max(1.0, app.scene.fps);
        const int f = frameOf(app, app.time);
        auto camName = [&](int c) -> std::string {
            if (c >= 1000) return c - 1000 < (int)app.scene.cameras.size() ? app.scene.cameras[c - 1000].name + " (file)" : std::string("(missing)");
            if (c >= 0) return c < (int)app.userCameras.size() ? app.userCameras[c].name : std::string("(missing)");
            return "Perspective";
        };
        const int current = app.activeCamera >= 0 ? 1000 + app.activeCamera : app.viewCam;
        if (ImGui::Checkbox("Use camera cuts", &app.useCuts)) app.timeJumped = true;
        ImGui::SameLine(); helpMarker("On: playing / scrubbing switches cameras at each cut. Picking a camera by hand turns this off.\nSave views as cameras (Persp menu > Save current view as camera), look through one,\nmove it and key it (S) - each camera has its own keys.");
        ImGui::Separator();
        if (!ImGui::IsAnyItemActive()) std::sort(app.cuts.begin(), app.cuts.end(), [](const App::Cut& a, const App::Cut& b) { return a.frame < b.frame; });
        int remove = -1;
        for (int i = 0; i < (int)app.cuts.size(); i++) {
            App::Cut& c = app.cuts[i];
            ImGui::PushID(i);
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5);
            ImGui::InputInt("##f", &c.frame);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
            if (ImGui::BeginCombo("##c", camName(c.cam).c_str())) {
                if (ImGui::Selectable("Perspective", c.cam == -1)) c.cam = -1;
                for (int k = 0; k < (int)app.userCameras.size(); k++) { ImGui::PushID(k); if (ImGui::Selectable(app.userCameras[k].name.c_str(), c.cam == k)) c.cam = k; ImGui::PopID(); }
                for (int k = 0; k < (int)app.scene.cameras.size(); k++) { ImGui::PushID(1000 + k); if (ImGui::Selectable((app.scene.cameras[k].name + " (file)").c_str(), c.cam == 1000 + k)) c.cam = 1000 + k; ImGui::PopID(); }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Go")) { app.time = c.frame / fps; app.playing = false; app.timeJumped = true; }
            ImGui::SameLine();
            if (ImGui::SmallButton("x")) remove = i;
            ImGui::PopID();
        }
        if (remove >= 0) { app.cuts.erase(app.cuts.begin() + remove); app.timeJumped = true; }
        if (app.cuts.empty()) ImGui::TextDisabled("No cuts yet.");
        ImGui::Separator();
        if (ImGui::Button(("Cut to " + camName(current) + " at frame " + std::to_string(f)).c_str(), ImVec2(-FLT_MIN, 0))) {
            bool done = false;
            for (App::Cut& c : app.cuts) if (c.frame == f) { c.cam = current; done = true; }
            if (!done) app.cuts.push_back({ f, current });
            app.useCuts = true; app.timeJumped = true;
            showToast(app, "Cut keyed: frame " + std::to_string(f) + " -> " + camName(current));
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("From this frame, look through the camera you're looking through now.");
        if (ImGui::Button("New camera from this view + cut here", ImVec2(-FLT_MIN, 0))) {
            addCameraFromView(app);
            const int k = (int)app.userCameras.size() - 1;
            setViewCam(app, k, false);
            bool done = false;
            for (App::Cut& c : app.cuts) if (c.frame == f) { c.cam = k; done = true; }
            if (!done) app.cuts.push_back({ f, k });
            app.useCuts = true; app.timeJumped = true;
            showToast(app, app.userCameras[k].name + " - looking through it; move it and key it (S)");
        }
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Camera shake")) ImGui::OpenPopup("##shake");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Key a handheld wobble or an impact on the camera (the 'Shake' channel in the Graph Editor).");
    if (ImGui::BeginPopup("##shake")) {
        const double t = app.time, fps = std::max(1.0, app.scene.fps);
        const int f = frameOf(app, t);
        auto keyAt = [&](int frame, float v, uint8_t tan) { app.curves["cam.shake"].setKey(frame / fps, v, tan); };
        auto done = [&](const char* msg) { g_keyDirty = true; updateKeyRange(app); app.timeJumped = true; showToast(app, msg); };
        ImGui::TextDisabled("Camera shake  (frame %d)", f);
        ImGui::Separator();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
        ImGui::InputInt("Hit length (frames)", &app.shakeHitFrames);
        app.shakeHitFrames = std::clamp(app.shakeHitFrames, 2, 240);
        if (ImGui::Button("Impact here", ImVec2(-FLT_MIN, 0))) {   // 0 just before, full on this frame, dying away
            keyAt(f - 1, 0.0f, TanLinear); keyAt(f, 1.0f, TanLinear);
            keyAt(f + std::max(1, app.shakeHitFrames / 4), 0.45f, TanAuto); keyAt(f + app.shakeHitFrames, 0.0f, TanFlat);
            done("Impact keyed - a jolt that dies away");
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("A hit, explosion, landing: full shake on this frame, gone after the hit length.");
        if (ImGui::Button("Start handheld here", ImVec2(-FLT_MIN, 0))) { keyAt(f, 0.35f, TanFlat); done("Handheld keyed from here (key Stop to end it)"); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("A gentle, constant handheld wobble from this frame on.");
        if (ImGui::Button("Ramp up to here", ImVec2(-FLT_MIN, 0))) { keyAt(std::max(0, f - app.shakeHitFrames), 0.0f, TanFlat); keyAt(f, 1.0f, TanFlat); done("Shake builds up to this frame"); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Rumble growing over the hit length, up to full on this frame (an earthquake, something coming).");
        if (ImGui::Button("Stop here", ImVec2(-FLT_MIN, 0))) { keyAt(f, 0.0f, TanFlat); done("Shake stops here"); }
        if (ImGui::Button("Remove all shake", ImVec2(-FLT_MIN, 0))) { app.curves.erase("cam.shake"); app.camShake = 0; done("Camera shake removed"); }
        ImGui::Separator();
        ImGui::TextDisabled("Feel (for all of it)");
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9); ImGui::SliderFloat("Amount", &app.shakeAmount, 0.0f, 8.0f, "%.1f deg");
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9); ImGui::SliderFloat("Speed", &app.shakeSpeed, 0.5f, 30.0f, "%.1f /s");
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9); ImGui::SliderFloat("Roughness", &app.shakeRough, 0.0f, 1.0f);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9); ImGui::SliderFloat("Roll", &app.shakeRoll, 0.0f, 1.5f);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9); ImGui::SliderFloat("Position jolt", &app.shakeMove, 0.0f, 20.0f, "%.1f cm");
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
        if (ImGui::SliderFloat("Shake now", &app.camShake, 0.0f, 2.0f)) { if (app.autoKey) setKey(app, "cam.shake", app.time); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The Shake value on this frame (Key / Auto key keep it).");
        ImGui::EndPopup();
    }
}
// Docked panels that must show all their rows: the splitters stop there (imgui.cpp asks this)
static float g_timelineMinH = 0;
static float dockMinSize(ImGuiDockNode* n, int axis) {
    if (!n) return 0;
    if (n->IsSplitNode()) {
        float a = dockMinSize(n->ChildNodes[0], axis), b = dockMinSize(n->ChildNodes[1], axis);
        return n->SplitAxis == axis ? a + b : std::max(a, b);
    }
    if (axis != ImGuiAxis_Y) return 0;
    for (ImGuiWindow* w : n->Windows) if (w && std::strstr(w->Name, "###timeline")) return g_timelineMinH;
    return 0;
}
static void timelineWindow(App& app) {
    if (!app.showTimeline) return;
    {   // like Maya's time slider: no tab on top, the frame bar is the first thing in the panel
        ImGuiWindowClass wc;
        wc.DockNodeFlagsOverrideSet = ImGuiDockNodeFlags_AutoHideTabBar;
        ImGui::SetNextWindowClass(&wc);
    }
    if (!ImGui::Begin(IL(IC_PLAY, "Timeline###timeline"), &app.showTimeline)) { ImGui::End(); return; }
    Scene& sc = app.scene;
    const bool hasAnim = sc.currentClip >= 0;
    const int first = frameOf(app, sc.timeBegin()), last = std::max(first, frameOf(app, sc.timeEnd()));
    const double frameTime = 1.0 / sc.fps;
    const float fs = ImGui::GetFontSize();
    const double timeBefore = app.time;
    const int rs = playStartFrame(app), re = playEndFrame(app);

    // ---- Row 0: keys (like Maya's tangent buttons, above the time slider)
    keyToolbar(app);
    // ---- Row 1 (Maya's Time Slider): frame bar | current frame | playback buttons
    int frame = frameOf(app, app.time);
    const float fieldW = fs * 4.0f, buttonsW = fs * 1.45f * 5 + 40.0f * ImGui::GetStyle().FontScaleDpi;
    const float rulerH = fs * 2.2f;
    const float row1Y = ImGui::GetCursorPosY();
    if (timeRuler(app, first, last, frame, std::max(100.0f, ImGui::GetContentRegionAvail().x - fieldW - buttonsW - ImGui::GetStyle().ItemSpacing.x * 2), rulerH)) {
        app.time = frame * frameTime;
        app.playing = false;
    }
    ImGui::SameLine();
    ImGui::SetCursorPosY(row1Y + (rulerH - ImGui::GetFrameHeight()) * 0.5f);
    ImGui::SetNextItemWidth(fieldW);
    if (ImGui::InputInt("##curframe", &frame, 0, 0)) { app.time = std::clamp(frame, first, last) * frameTime; app.playing = false; }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Current frame (type a number)");
    ImGui::SameLine();
    // playback buttons, Maya order, drawn like the toolbar icons (play is green)
    {
        ImGui::SetCursorPosY(row1Y + (rulerH - fs * 1.45f - 6) * 0.5f);
        const float isz = fs * 1.45f;
        auto ib = [&](const char* id, int icon, const char* tip) { bool r = iconButton(id, icon, false, tip, isz); ImGui::SameLine(0, 1); return r; };
        if (ib("##tostart", Icon_to_start, "Go to start|Home")) { app.time = rs * frameTime; app.playing = false; }
        if (ib("##stepback", Icon_step_back, "Step back one frame|Left arrow")) { app.time = std::max((double)rs, (double)frameOf(app, app.time) - 1) * frameTime; app.playing = false; }
        if (ib("##play", app.playing ? Icon_pause : Icon_play, app.playing ? "Pause|Space" : "Play|Space")) app.playing = !app.playing;
        if (ib("##stepfwd", Icon_step_forward, "Step forward one frame|Right arrow")) { app.time = std::min((double)re, (double)frameOf(app, app.time) + 1) * frameTime; app.playing = false; }
        if (iconButton("##toend", Icon_to_end, false, "Go to end|End", isz)) { app.time = re * frameTime; app.playing = false; }
    }
    ImGui::SetCursorPosY(row1Y + rulerH + ImGui::GetStyle().ItemSpacing.y);

    // ---- Row 2 (Maya's Range Slider): range start | range bar | range end | fps | loop / speed
    ImGui::SetNextItemWidth(fs * 3.6f);
    int ps = rs, pe = re;
    if (ImGui::InputInt("##pstart", &ps, 0, 0)) app.playStart = std::clamp(ps, first, re);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Playback start frame");
    ImGui::SameLine();
    const float controlsW = fs * 17.0f;
    float barW = std::max(fs * 8, ImGui::GetContentRegionAvail().x - controlsW - fs * 4.0f);
    rangeBar(app, first, last, barW, ImGui::GetFrameHeight());
    ImGui::SameLine();
    ImGui::SetNextItemWidth(fs * 3.6f);
    if (ImGui::InputInt("##pend", &pe, 0, 0)) app.playEnd = std::clamp(pe, rs, last);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Playback end frame");
    ImGui::SameLine();
    {   // frame rate
        static const double rates[] = { 12, 15, 24, 25, 30, 48, 50, 60, 120 };
        char cur[32]; snprintf(cur, sizeof(cur), "%g fps", sc.fps);
        ImGui::SetNextItemWidth(fs * 5.2f);
        if (ImGui::BeginCombo("##fps", cur)) {
            char file[48]; snprintf(file, sizeof(file), "From the file");
            if (ImGui::Selectable(file, sc.fpsOverride <= 0)) setSceneFps(app, 0);
            for (double r : rates) {
                char b[16]; snprintf(b, sizeof(b), "%g fps", r);
                if (ImGui::Selectable(b, sc.fpsOverride == r)) setSceneFps(app, r);
            }
            ImGui::Separator();
            ImGui::TextDisabled("When changing the rate:");
            if (ImGui::RadioButton("Keep timing (same speed)", !g_keepFrames)) g_keepFrames = false;
            if (ImGui::RadioButton("Keep frame numbers (re-time)", g_keepFrames)) g_keepFrames = true;
            ImGui::TextDisabled("Re-time: frame 24 stays frame 24, so the motion\nspeeds up or slows down (Maya's keep keys).");
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("Scene frame rate: playback, frame numbers and renders. Playback steps whole frames,\nso 12 fps looks like 12 fps (anime 'on twos' at 24 = 12). Turn on smooth playback in Preferences.");
    }
    ImGui::SameLine();
    ImGui::Checkbox("Loop", &app.loop);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(fs * 4.5f);
    ImGui::SliderFloat("##speed", &app.speed, 0.1f, 2.0f, "%.2fx");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Playback speed");

    // ---- Row 3: clip, turntable, import
    if (!sc.clips.empty()) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(kLabelText, "Clip");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(fs * 14);
        char seqLabel[64];
        snprintf(seqLabel, sizeof(seqLabel), "Sequence (%zu clips)", sc.sequence.size());
        const char* clipLabel = (sc.sequenceOn && !sc.sequence.empty()) ? seqLabel : hasAnim ? sc.clips[sc.currentClip].name.c_str() : "(none)";
        if (ImGui::BeginCombo("##clip", clipLabel)) {
            if (!sc.sequence.empty() && ImGui::Selectable(seqLabel, sc.sequenceOn)) { sc.sequenceOn = true; app.showSequencer = true; app.timeJumped = true; app.playStart = app.playEnd = -1; }
            for (int i = 0; i < (int)sc.clips.size(); i++)
                if (ImGui::Selectable(sc.clips[i].name.c_str(), !sc.sequenceOn && sc.currentClip == i)) {
                    sc.sequenceOn = false;
                    sc.selectClip(i);
                    app.timeJumped = true;
                    app.playStart = app.playEnd = -1;
                    app.time = sc.timeBegin();
                    app.exportStart = frameOf(app, sc.timeBegin());
                    app.exportEnd = frameOf(app, sc.timeEnd());
                }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%d frames, %.2f s", last - first + 1, (last - first) / sc.fps);
        ImGui::SameLine();
    } else {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("No animation in this file."); ImGui::SameLine();
    }
    ImGui::Checkbox("Turntable", &app.turntable); ImGui::SameLine();
    ImGui::SetNextItemWidth(fs * 6);
    ImGui::SliderFloat("##spin", &app.turntableSpeed, -120.0f, 120.0f, "%.0f deg/s");
    ImGui::SameLine();
    if (ImGui::SmallButton("Reset spin")) app.turntableAngle = 0;
    ImGui::SameLine();
    if (ImGui::SmallButton("Import animation...")) importAnimationDialog(app);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Play another FBX's animation on this skeleton (joints matched by name, like Unreal).");
    if (app.time != timeBefore) app.timeJumped = true;   // a scrub/step: snap physics to the new pose
    g_timelineMinH = ImGui::GetCursorPosY() + ImGui::GetStyle().WindowPadding.y;   // the splitter above / below can't squash it smaller
    ImGui::End();
}

// ---------------------------------------------------------------------------
// Graph Editor (Maya-like): the selection's keyed attributes as curves. Move keys, change tangents.
// ---------------------------------------------------------------------------
static bool g_graphFocused = false;
static double g_gT0 = 0, g_gT1 = 5;
static float g_gV0 = -1, g_gV1 = 1;
static bool g_gNeedFrame = true;
static std::string g_gObj;
static std::set<std::string> g_gHidden;   // channels unticked in the list
static bool g_gAll = false;               // every keyed attribute, not just the selection's
static int g_gDrag = 0;                   // 1 keys, 2 box, 3 pan, 4 tangent, 5 scrub
static ImVec2 g_gDragStart;
static double g_gDragT0, g_gDragT1; static float g_gDragV0, g_gDragV1;
static std::string g_gTanCurve; static int g_gTanKey = -1; static int g_gTanSide = 1;
static std::vector<std::pair<std::string, std::vector<Key>>> g_gOrig;   // keys at the start of a drag
static ImU32 chanColor(const std::string& id, int i) {
    std::string o, a; splitChan(id, o, a);
    if (!a.empty() && (a.back() == 'x' || a == "r") && a != "focus") return IM_COL32(230, 80, 80, 255);
    if (!a.empty() && (a.back() == 'y' || a == "g") && a != "yaw") return IM_COL32(110, 210, 90, 255);
    if (!a.empty() && (a.back() == 'z' || a == "b")) return IM_COL32(90, 150, 250, 255);
    static const ImU32 c[6] = { IM_COL32(240, 200, 80, 255), IM_COL32(80, 220, 220, 255), IM_COL32(230, 120, 230, 255), IM_COL32(250, 150, 70, 255), IM_COL32(170, 170, 250, 255), IM_COL32(200, 200, 200, 255) };
    return c[i % 6];
}
// ---- key clipboard (Maya: copy / paste keys). Times are kept relative to the first copied key.
static std::vector<std::pair<std::string, std::vector<Key>>> g_keyClip;
static int copyKeys(App& app, bool selectedOnly, const std::string& obj, double atTime, bool cut) {
    g_keyClip.clear();
    double t0 = 1e30;
    const double eps = 0.5 / std::max(1.0, app.scene.fps);
    for (auto& kv : app.curves) {
        if (!selectedOnly && kv.first.compare(0, obj.size() + 1, obj + ".") != 0) continue;
        std::vector<Key> ks;
        for (const Key& k : kv.second.keys) if (selectedOnly ? k.selected != 0 : std::fabs(k.t - atTime) < eps) { ks.push_back(k); t0 = std::min(t0, k.t); }
        if (!ks.empty()) g_keyClip.push_back({ kv.first, ks });
    }
    int n = 0;
    for (auto& c : g_keyClip) for (Key& k : c.second) { k.t -= t0; n++; }
    if (cut && n) {
        for (auto it = app.curves.begin(); it != app.curves.end();) {
            auto& ks = it->second.keys;
            ks.erase(std::remove_if(ks.begin(), ks.end(), [&](const Key& k) { return selectedOnly ? k.selected != 0 : (it->first.compare(0, obj.size() + 1, obj + ".") == 0 && std::fabs(k.t - atTime) < eps); }), ks.end());
            it->second.update();
            if (ks.empty()) it = app.curves.erase(it); else ++it;
        }
    }
    return n;
}
// pasted at `at` (replacing keys there); onto `obj` when given (the same attributes of another object), else where they came from
static int pasteKeys(App& app, double at, const std::string& obj) {
    if (g_keyClip.empty()) return 0;
    const double eps = 0.5 / std::max(1.0, app.scene.fps);
    // one source object onto the selection: retarget
    std::string srcObj; bool oneObj = true;
    for (auto& c : g_keyClip) { std::string o, a; splitChan(c.first, o, a); if (srcObj.empty()) srcObj = o; else if (o != srcObj) oneObj = false; }
    for (auto& kv : app.curves) for (Key& k : kv.second.keys) k.selected = 0;
    int n = 0;
    for (auto& c : g_keyClip) {
        std::string id = c.first;
        if (oneObj && !obj.empty() && srcObj != obj) { std::string o, a; splitChan(id, o, a); id = obj + "." + a; }
        Curve& cv = app.curves[id];
        for (Key k : c.second) {
            k.t = keyFrameTime(app, at + k.t);
            k.selected = 1;
            int e = cv.find(k.t, eps);
            if (e >= 0) cv.keys[e] = k; else cv.keys.push_back(k);
            n++;
        }
        cv.sort(); cv.update();
    }
    g_keyDirty = true; updateKeyRange(app); app.timeJumped = true;
    return n;
}
static void graphEditorWindow(App& app) {
    g_graphFocused = false;
    if (!app.showGraph) return;
    ImGui::SetNextWindowSize(ImVec2(900, 420), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(IL(IC_PLAY, "Graph Editor###graph"), &app.showGraph)) { ImGui::End(); return; }
    g_graphFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    const float fs = ImGui::GetFontSize();
    ImGuiIO& io = ImGui::GetIO();
    const double fps = std::max(1.0, app.scene.fps);
    const std::string obj = selChanObject(app);
    if (obj != g_gObj) { g_gObj = obj; g_gNeedFrame = true; }
    bool changed = false;
    // which curves
    std::vector<std::string> ids;
    if (g_gAll) { for (auto& kv : app.curves) if (!kv.second.keys.empty()) ids.push_back(kv.first); }
    else for (const ChanInfo& c : objectChannels(obj)) ids.push_back(c.id);
    // ---- toolbar
    auto forSel = [&](auto fn) { for (auto& kv : app.curves) { bool any = false; for (Key& k : kv.second.keys) if (k.selected) { fn(k); any = true; } if (any) { kv.second.sort(); kv.second.update(); changed = true; } } };
    auto tanBtn = [&](const char* label, uint8_t t, const char* tip) {
        if (ImGui::Button(label)) forSel([&](Key& k) { k.tangent = t; });
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tip);
        ImGui::SameLine();
    };
    tanBtn("Auto", TanAuto, "Smooth tangents that never overshoot (Maya's Auto)");
    tanBtn("Spline", TanFree, "Keep the tangent as it is, so you can drag its handles");
    tanBtn("Linear", TanLinear, "Straight lines between keys");
    tanBtn("Flat", TanFlat, "Eases in and out of the key");
    tanBtn("Stepped", TanStep, "Holds the value until the next key (blocking)");
    {   // weighted / non-weighted (the curves with selected keys, or all shown)
        bool anyW = false, anyN = false, anySel = false;
        for (auto& kv : app.curves) for (const Key& k : kv.second.keys) if (k.selected) { anySel = true; (kv.second.weighted ? anyW : anyN) = true; break; }
        if (!anySel) for (auto& kv : app.curves) (kv.second.weighted ? anyW : anyN) = true;
        bool w = anyW && !anyN;
        ImGui::SameLine(0, fs);
        if (ImGui::Checkbox("Weighted", &w)) {
            for (auto& kv : app.curves) {
                bool has = !anySel;
                for (const Key& k : kv.second.keys) has |= k.selected != 0;
                if (has) { kv.second.weighted = w; changed = true; }
            }
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Weighted tangents (Maya): drag a handle longer or shorter to change how\nslowly the curve eases in or out, not just its angle. Off: handles only set the angle.\nApplies to the curves with selected keys (or all of them).");
    }
    ImGui::SameLine(0, fs);
    if (ImGui::Button("Frame (F)")) g_gNeedFrame = true;
    ImGui::SameLine();
    ImGui::Checkbox("All keyed", &g_gAll);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Show every keyed attribute in the scene, not just the selection's");
    ImGui::SameLine();
    {   // the same switch as the Timeline's (red when on)
        const bool on = app.autoKey;
        if (on) { ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.16f, 0.14f, 1)); ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.22f, 0.2f, 1)); }
        if (ImGui::Button("Auto key##graph")) app.autoKey = !app.autoKey;
        if (on) ImGui::PopStyleColor(2);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("On (red): changing an attribute that has keys keys it at the current frame.");
    }
    // the selected key's numbers
    Key* one = nullptr; Curve* oneCurve = nullptr; int nSel = 0;
    for (auto& kv : app.curves) for (Key& k : kv.second.keys) if (k.selected) { one = &k; oneCurve = &kv.second; nSel++; }
    if (nSel == 1) {
        ImGui::SameLine(0, fs);
        int f = (int)std::lround(one->t * fps);
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Frame"); ImGui::SameLine();
        ImGui::SetNextItemWidth(fs * 4);
        if (ImGui::DragInt("##kf", &f, 0.2f)) { one->t = f / fps; oneCurve->sort(); oneCurve->update(); changed = true; }
        ImGui::SameLine(); ImGui::TextUnformatted("Value"); ImGui::SameLine();
        ImGui::SetNextItemWidth(fs * 5);
        if (ImGui::DragFloat("##kv", &one->v, 0.01f, 0, 0, "%.3f")) { oneCurve->update(); changed = true; }
    } else if (nSel > 1) { ImGui::SameLine(0, fs); ImGui::TextDisabled("%d keys", nSel); }
    // ---- channel list (left)
    const float listW = fs * 17;
    ImGui::BeginChild("##chans", ImVec2(listW, 0), ImGuiChildFlags_Borders);
    {
        if (!g_gAll) {
            ImGui::TextDisabled("%s", obj == "cam" ? "Camera (nothing selected)" : obj.empty() ? "(this can't be keyed)" : selectionName(app));
            const double tk = keyFrameTime(app, app.time);
            for (size_t i = 0; i < ids.size(); i++) {
                const std::string& id = ids[i];
                ImGui::PushID(id.c_str());
                auto it = app.curves.find(id);
                const bool keyed = it != app.curves.end() && !it->second.keys.empty();
                const bool here = keyed && it->second.find(tk) >= 0;
                // key diamond: set / remove the key at this frame
                ImVec2 p = ImGui::GetCursorScreenPos();
                const float d = fs * 0.36f;
                if (ImGui::InvisibleButton("##k", ImVec2(fs * 1.1f, ImGui::GetFrameHeight()))) {
                    if (here) { it->second.keys.erase(it->second.keys.begin() + it->second.find(tk)); it->second.update(); if (it->second.keys.empty()) app.curves.erase(it); updateKeyRange(app); }
                    else setKey(app, id, app.time);
                    changed = true;
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip(here ? "Remove the key at this frame" : "Key this at this frame");
                ImVec2 c(p.x + fs * 0.55f, p.y + ImGui::GetFrameHeight() * 0.5f);
                ImDrawList* dl = ImGui::GetWindowDrawList();
                ImU32 col = here ? IM_COL32(230, 60, 60, 255) : keyed ? IM_COL32(230, 150, 60, 255) : IM_COL32(120, 120, 130, 255);
                if (here || keyed) dl->AddQuadFilled(ImVec2(c.x, c.y - d), ImVec2(c.x + d, c.y), ImVec2(c.x, c.y + d), ImVec2(c.x - d, c.y), col);
                else dl->AddQuad(ImVec2(c.x, c.y - d), ImVec2(c.x + d, c.y), ImVec2(c.x, c.y + d), ImVec2(c.x - d, c.y), col);
                ImGui::SameLine(0, 2);
                bool vis = !g_gHidden.count(id);
                ImGui::PushStyleColor(ImGuiCol_CheckMark, ImGui::ColorConvertU32ToFloat4(chanColor(id, (int)i)));
                if (ImGui::Checkbox("##v", &vis)) { if (vis) g_gHidden.erase(id); else g_gHidden.insert(id); }
                ImGui::PopStyleColor();
                ImGui::SameLine();
                std::string o, a; splitChan(id, o, a);
                float v = 0;
                chanGet(app, id, v);
                // the name on the left, the value field on the right
                const std::string name = objectChannels(o).empty() ? a : chanLabel(id);
                const float nameW = fs * 6.8f, x0 = ImGui::GetCursorPosX();
                ImGui::AlignTextToFramePadding();
                ImGui::PushStyleColor(ImGuiCol_Text, kLabelText);
                ImGui::TextUnformatted(name.c_str());
                ImGui::PopStyleColor();
                ImGui::SameLine(x0 + nameW);
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::DragFloat("##val", &v, trsIndex(a) >= 3 && trsIndex(a) < 6 ? 0.5f : 0.01f, 0, 0, "%.3f")) {
                    Mat4* m = trsIndex(a) >= 0 ? chanMatrix(app, o) : nullptr;
                    if (m) { float trs[9]; matrixTRS(*m, trs); trs[trsIndex(a)] = v; *m = trsMatrix(trs); }
                    else if (float* fp = chanFloat(app, o, a)) *fp = v;
                    app.timeJumped = true;
                    if (keyed && app.autoKey) setKey(app, id, app.time);
                }
                ImGui::PopID();
            }
            if (ids.empty()) ImGui::TextWrapped("Select an object, a light, or nothing (the camera).");
        } else {
            for (size_t i = 0; i < ids.size(); i++) {
                bool vis = !g_gHidden.count(ids[i]);
                ImGui::PushID(ids[i].c_str());
                ImGui::PushStyleColor(ImGuiCol_CheckMark, ImGui::ColorConvertU32ToFloat4(chanColor(ids[i], (int)i)));
                if (ImGui::Checkbox(ids[i].c_str(), &vis)) { if (vis) g_gHidden.erase(ids[i]); else g_gHidden.insert(ids[i]); }
                ImGui::PopStyleColor();
                ImGui::PopID();
            }
            if (ids.empty()) ImGui::TextWrapped("Nothing is keyed yet.");
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    // ---- the graph
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImVec2 sz = ImGui::GetContentRegionAvail();
    sz.x = std::max(sz.x, 100.0f); sz.y = std::max(sz.y, 80.0f);
    ImGui::InvisibleButton("##graph", sz, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
    const bool hovered = ImGui::IsItemHovered();
    g_graphHovered = hovered;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p1(p0.x + sz.x, p0.y + sz.y);
    const float rulerH = fs * 1.2f;
    std::vector<std::pair<std::string, Curve*>> shown;
    for (size_t i = 0; i < ids.size(); i++) {
        auto it = app.curves.find(ids[i]);
        if (it != app.curves.end() && !it->second.keys.empty() && !g_gHidden.count(ids[i])) shown.push_back({ ids[i], &it->second });
    }
    // framing
    if ((g_gNeedFrame || (hovered && ImGui::IsKeyPressed(ImGuiKey_F, false)) || (hovered && ImGui::IsKeyPressed(ImGuiKey_A, false))) && !shown.empty()) {
        double t0 = 1e30, t1 = -1e30; float v0 = 1e30f, v1 = -1e30f;
        bool selOnly = ImGui::IsKeyPressed(ImGuiKey_F, false) && nSel > 0;
        for (auto& sc : shown) {
            for (const Key& k : sc.second->keys) if (!selOnly || k.selected) { t0 = std::min(t0, k.t); t1 = std::max(t1, k.t); }
            for (double t = sc.second->keys.front().t; t <= sc.second->keys.back().t + 1e-9; t += 1.0 / fps) { float v = sc.second->eval(t); v0 = std::min(v0, v); v1 = std::max(v1, v); }
        }
        if (t1 - t0 < 1.0 / fps) { t0 -= 1; t1 += 1; }
        if (v1 - v0 < 1e-3f) { v0 -= 1; v1 += 1; }
        const double pt = (t1 - t0) * 0.08; const float pv = (v1 - v0) * 0.12f;
        g_gT0 = t0 - pt; g_gT1 = t1 + pt; g_gV0 = v0 - pv; g_gV1 = v1 + pv;
        g_gNeedFrame = false;
    } else if (g_gNeedFrame && shown.empty()) { g_gT0 = app.scene.timeBegin(); g_gT1 = std::max(g_gT0 + 1, app.scene.timeEnd()); g_gV0 = -1; g_gV1 = 1; }
    const float gy0 = p0.y + rulerH, gy1 = p1.y;
    auto X = [&](double t) { return p0.x + (float)((t - g_gT0) / (g_gT1 - g_gT0) * sz.x); };
    auto Y = [&](float v) { return gy1 - (v - g_gV0) / (g_gV1 - g_gV0) * (gy1 - gy0); };
    auto T = [&](float x) { return g_gT0 + (x - p0.x) / sz.x * (g_gT1 - g_gT0); };
    auto V = [&](float y) { return g_gV0 + (gy1 - y) / (gy1 - gy0) * (g_gV1 - g_gV0); };
    dl->PushClipRect(p0, p1, true);
    dl->AddRectFilled(p0, p1, IM_COL32(38, 38, 42, 255));
    dl->AddRectFilled(p0, ImVec2(p1.x, gy0), IM_COL32(30, 30, 34, 255));
    {   // grid: frames and values
        double pxPerFrame = sz.x / ((g_gT1 - g_gT0) * fps);
        int step = 1;
        while (pxPerFrame * step < fs * 3.0f) step = step < 5 ? 5 : step * 2;
        for (int f = (int)std::floor(g_gT0 * fps / step) * step; f <= (int)std::ceil(g_gT1 * fps); f += step) {
            float x = X(f / fps);
            dl->AddLine(ImVec2(x, gy0), ImVec2(x, gy1), IM_COL32(255, 255, 255, 14));
            char b[16]; snprintf(b, sizeof(b), "%d", f);
            dl->AddText(ImVec2(x + 2, p0.y), IM_COL32(150, 150, 160, 255), b);
        }
        float range = g_gV1 - g_gV0;
        float vs = std::pow(10.0f, std::floor(std::log10(std::max(1e-6f, range / 4))));
        if (range / vs > 16) vs *= 5; else if (range / vs > 8) vs *= 2;
        for (float v = std::floor(g_gV0 / vs) * vs; v <= g_gV1; v += vs) {
            float y = Y(v);
            dl->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), std::fabs(v) < vs * 0.01f ? IM_COL32(255, 255, 255, 40) : IM_COL32(255, 255, 255, 14));
            char b[24]; snprintf(b, sizeof(b), "%g", std::fabs(v) < vs * 0.01f ? 0.0f : v);
            dl->AddText(ImVec2(p0.x + 3, y - fs), IM_COL32(130, 130, 140, 255), b);
        }
        // the clip / timeline range
        float xa = X(app.scene.timeBegin()), xb = X(app.scene.timeEnd());
        dl->AddRectFilled(ImVec2(p0.x, gy0), ImVec2(xa, gy1), IM_COL32(0, 0, 0, 40));
        dl->AddRectFilled(ImVec2(xb, gy0), ImVec2(p1.x, gy1), IM_COL32(0, 0, 0, 40));
    }
    // curves and keys
    struct Hit { Curve* c; int k; int part; };   // part 0 key, -1 in-handle, 1 out-handle
    Hit hit{ nullptr, -1, 0 };
    float hitD = fs * 0.55f;
    const ImVec2 mp = io.MousePos;
    const float handlePx = fs * 3.0f;
    auto handlePos = [&](const Curve& c, int ki, int side) {   // weighted: its real length; otherwise a fixed screen length
        const Key& k = c.keys[ki];
        float sx = (float)(sz.x / (g_gT1 - g_gT0)), sy = (gy1 - gy0) / (g_gV1 - g_gV0);
        float slope = side < 0 ? k.inSlope : k.outSlope;
        if (c.weighted) {
            int nb = ki + side;
            double h = (nb >= 0 && nb < (int)c.keys.size()) ? std::fabs(c.keys[nb].t - k.t) : 1.0 / fps * 6;
            double w = side < 0 ? inW(k, h) : outW(k, h);
            return ImVec2(X(k.t + side * w), Y(k.v + side * slope * (float)w));
        }
        float dx = sx, dy = -slope * sy;
        float l = std::sqrt(dx * dx + dy * dy);
        return ImVec2(X(k.t) + side * dx / l * handlePx, Y(k.v) + side * dy / l * handlePx);
    };
    for (size_t ci = 0; ci < shown.size(); ci++) {
        Curve& c = *shown[ci].second;
        const ImU32 col = chanColor(shown[ci].first, (int)ci);
        std::vector<ImVec2> pts;
        for (float x = p0.x; x <= p1.x + 2; x += 2) pts.push_back(ImVec2(x, Y(c.eval(T(x)))));
        dl->AddPolyline(pts.data(), (int)pts.size(), col, 0, 1.6f);
        for (int k = 0; k < (int)c.keys.size(); k++) {
            const Key& key = c.keys[k];
            ImVec2 kp(X(key.t), Y(key.v));
            if (key.selected && key.tangent != TanStep && key.tangent != TanLinear) {
                for (int side : { -1, 1 }) {
                    ImVec2 h = handlePos(c, k, side);
                    dl->AddLine(kp, h, IM_COL32(200, 200, 210, 160));
                    dl->AddCircleFilled(h, 3.5f, IM_COL32(220, 220, 90, 255));
                    float d = std::hypot(mp.x - h.x, mp.y - h.y);
                    if (hovered && d < hitD) { hitD = d; hit = { &c, k, side }; }
                }
            }
            const float r = 3.5f;
            dl->AddRectFilled(ImVec2(kp.x - r, kp.y - r), ImVec2(kp.x + r, kp.y + r), key.selected ? IM_COL32(255, 230, 60, 255) : IM_COL32(20, 20, 20, 255));
            dl->AddRect(ImVec2(kp.x - r, kp.y - r), ImVec2(kp.x + r, kp.y + r), key.selected ? IM_COL32(255, 230, 60, 255) : col);
            float d = std::hypot(mp.x - kp.x, mp.y - kp.y);
            if (hovered && d < hitD) { hitD = d; hit = { &c, k, 0 }; }
        }
    }
    if (shown.empty())
        dl->AddText(ImVec2(p0.x + 12, gy0 + 10), IM_COL32(150, 150, 160, 255), "No keys to show. Key the selection with S (or the Key button), then change the frame and key again.");
    // playhead
    { float x = X(app.time); dl->AddLine(ImVec2(x, p0.y), ImVec2(x, gy1), IM_COL32(255, 160, 40, 220), 1.5f); }
    // ---- mouse
    if (hovered && io.MouseWheel != 0) {
        float z = std::pow(1.15f, -io.MouseWheel);
        double tm = T(mp.x); float vm = (float)V(mp.y);
        if (!io.KeyCtrl) { g_gT0 = tm + (g_gT0 - tm) * z; g_gT1 = tm + (g_gT1 - tm) * z; }
        if (!io.KeyShift) { g_gV0 = vm + (g_gV0 - vm) * z; g_gV1 = vm + (g_gV1 - vm) * z; }
    }
    bool anyKeySel = false;
    for (auto& kv : app.curves) { for (const Key& k : kv.second.keys) if (k.selected) { anyKeySel = true; break; } if (anyKeySel) break; }
    if (hovered && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Middle) && anyKeySel && mp.y >= gy0) {
        // Maya: middle-drag anywhere moves the selected keys (Shift: only along one axis)
        g_gDrag = 1; g_gDragStart = mp;
        g_gOrig.clear();
        for (auto& kv : app.curves) g_gOrig.push_back({ kv.first, kv.second.keys });
    } else if (hovered && io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        g_gDrag = 6; g_gDragStart = mp; g_gDragT0 = g_gT0; g_gDragV0 = g_gV0; g_gDragT1 = g_gT1; g_gDragV1 = g_gV1;   // Alt + right-drag: zoom
    } else if (hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Middle) || (io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)))) {
        g_gDrag = 3; g_gDragStart = mp; g_gDragT0 = g_gT0; g_gDragV0 = g_gV0;   // Alt + middle (or nothing selected): pan
    } else if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        g_gDragStart = mp;
        if (mp.y < gy0) g_gDrag = 5;
        else if (hit.c && hit.part != 0) {
            g_gDrag = 4; g_gTanKey = hit.k; g_gTanSide = hit.part;
            for (auto& kv : app.curves) if (&kv.second == hit.c) g_gTanCurve = kv.first;
        } else if (hit.c) {
            Key& k = hit.c->keys[hit.k];
            if (io.KeyCtrl) k.selected = !k.selected;
            else {
                if (!k.selected && !io.KeyShift) for (auto& kv : app.curves) for (Key& q : kv.second.keys) q.selected = 0;
                k.selected = 1;
            }
            g_gDrag = 1;
            g_gOrig.clear();
            for (auto& kv : app.curves) g_gOrig.push_back({ kv.first, kv.second.keys });
        } else {
            if (!io.KeyShift && !io.KeyCtrl) for (auto& kv : app.curves) for (Key& q : kv.second.keys) q.selected = 0;
            g_gDrag = 2;
        }
    }
    if (g_gDrag && (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Middle) || ImGui::IsMouseDown(ImGuiMouseButton_Right))) {
        const float dx = mp.x - g_gDragStart.x, dy = mp.y - g_gDragStart.y;
        if (g_gDrag == 6) {   // zoom about where the drag started: right / up = in
            const double tc = g_gDragT0 + (g_gDragStart.x - p0.x) / sz.x * (g_gDragT1 - g_gDragT0);
            const float vc = g_gDragV0 + (gy1 - g_gDragStart.y) / (gy1 - gy0) * (g_gDragV1 - g_gDragV0);
            const float zt = std::exp(-dx * 0.006f), zv = std::exp(dy * 0.006f);
            const bool onlyT = io.KeyShift && std::fabs(dx) > std::fabs(dy), onlyV = io.KeyShift && !onlyT;
            if (!onlyV) { g_gT0 = tc + (g_gDragT0 - tc) * zt; g_gT1 = tc + (g_gDragT1 - tc) * zt; }
            if (!onlyT) { g_gV0 = vc + (g_gDragV0 - vc) * zv; g_gV1 = vc + (g_gDragV1 - vc) * zv; }
        } else if (g_gDrag == 3) {
            double dt = -dx / sz.x * (g_gT1 - g_gT0); float dv = dy / (gy1 - gy0) * (g_gV1 - g_gV0);
            double w = g_gT1 - g_gT0; float h = g_gV1 - g_gV0;
            g_gT0 = g_gDragT0 + dt; g_gT1 = g_gT0 + w; g_gV0 = g_gDragV0 + dv; g_gV1 = g_gV0 + h;
        } else if (g_gDrag == 5) {
            app.time = std::max(0.0, std::round(T(mp.x) * fps) / fps); app.playing = false;
        } else if (g_gDrag == 1 && (std::fabs(dx) > 2 || std::fabs(dy) > 2)) {
            // move the selected keys: whole frames in time, free in value (Shift: one axis, whichever moved most)
            double dt = std::round((dx / sz.x * (g_gT1 - g_gT0)) * fps) / fps;
            float dv = -dy / (gy1 - gy0) * (g_gV1 - g_gV0);
            if (io.KeyShift) { if (std::fabs(dx) > std::fabs(dy)) dv = 0; else dt = 0; }
            for (auto& o : g_gOrig) {
                auto it = app.curves.find(o.first);
                if (it == app.curves.end() || it->second.keys.size() != o.second.size()) continue;
                bool any = false;
                for (size_t k = 0; k < o.second.size(); k++) {
                    Key q = o.second[k];
                    if (q.selected) { q.t = std::max(0.0, q.t + dt); q.v += dv; any = true; }
                    it->second.keys[k] = q;
                }
                if (any) { it->second.sort(); it->second.update(); }
            }
            changed = true;
        } else if (g_gDrag == 4) {
            auto it = app.curves.find(g_gTanCurve);
            if (it != app.curves.end() && g_gTanKey >= 0 && g_gTanKey < (int)it->second.keys.size()) {
                Key& k = it->second.keys[g_gTanKey];
                float hx = (mp.x - X(k.t)) * g_gTanSide, hy = (mp.y - Y(k.v)) * g_gTanSide;
                if (hx > 1.0f) {
                    float sx = (float)(sz.x / (g_gT1 - g_gT0)), sy = (gy1 - gy0) / (g_gV1 - g_gV0);
                    float slope = (-hy / sy) / (hx / sx);
                    k.tangent = TanFree; k.inSlope = k.outSlope = slope;
                    if (it->second.weighted) {   // the handle's length is the weight (Alt: angle only)
                        if (!io.KeyAlt) { float w = hx / sx; if (g_gTanSide < 0) k.inWeight = w; else k.outWeight = w; }
                    }
                    it->second.update();
                    changed = true;
                }
            }
        }
    }
    if (g_gDrag == 2) {   // box select
        ImVec2 a(std::min(g_gDragStart.x, mp.x), std::min(g_gDragStart.y, mp.y)), b(std::max(g_gDragStart.x, mp.x), std::max(g_gDragStart.y, mp.y));
        dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 25));
        dl->AddRect(a, b, IM_COL32(255, 255, 255, 120));
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            for (auto& sc : shown) for (Key& k : sc.second->keys) { float x = X(k.t), y = Y(k.v); if (x >= a.x && x <= b.x && y >= a.y && y <= b.y) k.selected = io.KeyCtrl ? !k.selected : 1; }
        }
    }
    if (g_gDrag && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle) && !ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
        if (g_gDrag == 1) {   // keys moved onto each other: the moved one wins
            for (auto& kv : app.curves) {
                auto& ks = kv.second.keys;
                for (size_t i = 0; i + 1 < ks.size();) {
                    if (std::fabs(ks[i].t - ks[i + 1].t) < 1e-6) ks.erase(ks.begin() + (ks[i].selected ? i + 1 : i));
                    else i++;
                }
                kv.second.update();
            }
        }
        g_gDrag = 0; g_gOrig.clear();
    }
    dl->PopClipRect();
    if (g_graphFocused && !io.WantTextInput && io.KeyCtrl && (ImGui::IsKeyPressed(ImGuiKey_C, false) || ImGui::IsKeyPressed(ImGuiKey_X, false))) {
        const bool cut = ImGui::IsKeyPressed(ImGuiKey_X, false);
        int n = copyKeys(app, true, obj, app.time, cut);
        if (cut && n) changed = true;
        showToast(app, n ? (std::to_string(n) + (cut ? " keys cut" : " keys copied")) : std::string("Select keys to copy"));
    }
    if (g_graphFocused && !io.WantTextInput && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
        int n = pasteKeys(app, keyFrameTime(app, app.time), g_gAll ? std::string() : obj);
        showToast(app, n ? (std::to_string(n) + " keys pasted at the current frame") : std::string("Nothing copied"));
    }
    if (g_graphFocused && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
        for (auto it = app.curves.begin(); it != app.curves.end();) {
            auto& ks = it->second.keys;
            ks.erase(std::remove_if(ks.begin(), ks.end(), [](const Key& k) { return k.selected; }), ks.end());
            it->second.update();
            if (ks.empty()) it = app.curves.erase(it); else ++it;
        }
        changed = true;
    }
    if (changed) { g_keyDirty = true; updateKeyRange(app); app.timeJumped = true; }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// Render
// ---------------------------------------------------------------------------
static void renderWindow(App& app) {
    if (!app.showExport) return;
    if (!ImGui::Begin(IL(IC_VIDEO, "Render###render"), &app.showExport)) { ImGui::End(); return; }
    ExportJob& j = app.job;
    const char* formats[] = { "MP4 video", "PNG frames", "MP4 + PNG frames" };

    // The main action first.
    if (j.active) {
        double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - j.started).count();
        char overlay[64];
        snprintf(overlay, sizeof(overlay), "%d / %d", j.index, j.total());
        ImGui::ProgressBar((float)j.index / j.total(), ImVec2(-1, 0), overlay);
        if (j.index > 0) ImGui::Text("~%.0f s left%s", secs / j.index * (j.total() - j.index), j.video ? "  (encoding MP4 as it goes)" : "");
        if (ImGui::Button("Cancel")) j.active = false;
    } else {
        float w = ImGui::GetContentRegionAvail().x;
        ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyle().Colors[ImGuiCol_SliderGrab]);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyle().Colors[ImGuiCol_SliderGrabActive]);
        std::string label = std::string(IL(IC_VIDEO, app.outputFormat == 1 ? "Render frames" : "Render MP4")) + "###renderbtn";
        if (ImGui::Button(label.c_str(), ImVec2(w * 0.6f, ImGui::GetFrameHeight() * 1.4f))) startExport(app, false);
        ImGui::PopStyleColor(2);
        ImGui::SameLine();
        if (ImGui::Button(IL(IC_PICTURE, "Still"), ImVec2(-FLT_MIN, ImGui::GetFrameHeight() * 1.4f))) startExport(app, true);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Save the current frame as a PNG.");
        if (!j.lastOutput.empty()) {
            ImGui::TextDisabled("Last: %s", j.lastOutput.c_str());
            if (ImGui::SmallButton("Open folder")) ShellExecuteW(nullptr, L"open", toWide(j.folder).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            if (j.lastOutput.size() > 4 && j.lastOutput.substr(j.lastOutput.size() - 4) == ".mp4") {
                ImGui::SameLine();
                if (ImGui::SmallButton("Play video")) ShellExecuteW(nullptr, L"open", toWide(j.lastOutput).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
        }
    }
    ImGui::Spacing();

    if (beginSection("Output")) {
        lCombo("Format", &app.outputFormat, formats, 3);
        helpMarker("MP4 (H.264) is encoded by Windows itself while rendering - no ffmpeg needed.\nPNG frames are lossless images for editing in other apps.");
        struct Res { const char* name; int w, h; };
        const Res presets[] = { { "1280 x 720 (HD)", 1280, 720 }, { "1920 x 1080 (Full HD)", 1920, 1080 },
                                { "1080 x 1080 (Square)", 1080, 1080 }, { "1080 x 1920 (Vertical)", 1080, 1920 },
                                { "2560 x 1440 (2K)", 2560, 1440 }, { "3840 x 2160 (4K)", 3840, 2160 } };
        char label[64];
        snprintf(label, sizeof(label), "%d x %d", app.exportW, app.exportH);
        if (lBeginCombo("Resolution", label)) {
            for (const Res& r : presets)
                if (ImGui::Selectable(r.name, app.exportW == r.w && app.exportH == r.h)) { app.exportW = r.w; app.exportH = r.h; }
            ImGui::EndCombo();
        }
        int wh[2] = { app.exportW, app.exportH };
        if (lInputInt2("Custom size", wh)) { app.exportW = std::clamp(wh[0], 16, 8192); app.exportH = std::clamp(wh[1], 16, 8192); }
        if (app.outputFormat != 1 && ((app.exportW & 1) || (app.exportH & 1)))
            ImGui::TextDisabled("Odd sizes lose 1 px in the MP4 (video needs even sizes).");
        lCheckbox("Show render frame in viewport", &app.matchRenderAspect);
        helpMarker("Crops the viewport to the render's aspect ratio so you can frame the shot.");
        lInputText("Folder", app.exportFolder, sizeof(app.exportFolder));
        helpMarker("Where renders go. Leave empty to use the 'renders' folder next to the app.");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::SmallButton("Browse...")) {
            std::string cur = app.exportFolder[0] ? app.exportFolder : (exeDirectory() + "renders");
            std::string p = pickFolderDialog(app.hwnd, cur);
            if (!p.empty()) snprintf(app.exportFolder, sizeof(app.exportFolder), "%s", p.c_str());
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Choose the folder renders are saved in.");
        lCheckbox("Ask where to save", &app.exportAsk);
        helpMarker("On: pressing Render opens a Save As window (starting in the Folder above) so you choose the file each time.\nOff: it saves straight into the Folder with the Name below.");
        lInputText("Name", app.exportName, sizeof(app.exportName));
        endSection();
    }
    if (beginSection("Frames")) {
        lInputInt("Start", &app.exportStart);
        lInputInt("End", &app.exportEnd);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::SmallButton("Use clip range")) {
            app.exportStart = frameOf(app, app.scene.timeBegin());
            app.exportEnd = frameOf(app, app.scene.timeEnd());
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%d frames, %.1f s", std::abs(app.exportEnd - app.exportStart) + 1, (std::abs(app.exportEnd - app.exportStart) + 1) / app.scene.fps);
        lCheckbox("Seamless loop", &app.exportSeamless);
        helpMarker("Leaves out the last frame of the range: in a looping clip it's the first pose again,\nwhich shows as a hitch when the video loops. Turn off for one-shot animations.");
        lCheckbox("360 turntable over the range", &app.exportTurntable);
        helpMarker("The model does one full spin across the frames (loops perfectly).");
        if (app.outputFormat != 1) {
            lInputInt("Repeat (loops)", &app.exportLoops);
            app.exportLoops = std::clamp(app.exportLoops, 1, 100);
            helpMarker("The video plays the range this many times in a row - a walk or run cycle x 4.\nIt's rendered once and repeated, so extra loops cost almost no render time (PNG frames are written once).\nTurn Seamless loop on so the joins don't hitch.");
            int frames = std::abs(app.exportEnd - app.exportStart) + 1;
            if (app.exportSeamless && frames > 2) frames--;
            const long long total = (long long)frames * app.exportLoops;
            const double secs = total / std::max(1.0, app.scene.fps);
            const double mbps = videoMbps(app.exportW, app.exportH, app.scene.fps, app.videoQuality);
            const double mb = mbps * secs / 8.0;
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
            ImGui::TextDisabled("%lld frames, %.1f s, about %.0f MB", total, secs, mb);
            if (total > 3000 || mb > 500) {
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.65f, 0.25f, 1.0f));
                ImGui::TextWrapped("Warning: that's a %s video. Fewer loops, a lower resolution or Standard bitrate keeps it smaller.", mb > 2000 ? "very big" : total > 3000 ? "long" : "big");
                ImGui::PopStyleColor();
            }
        }
        endSection();
    }
    if (beginSection("Quality")) {
        int q = app.exportHQ ? 1 : 0;
        leftLabel("Mode");
        ImGui::RadioButton("Playblast", &q, 0); ImGui::SameLine();
        ImGui::RadioButton("High quality", &q, 1);
        app.exportHQ = q == 1;
        if (app.outputFormat != 1) {
            const char* vq[] = { "Standard (smaller file)", "High", "Maximum (for editing)" };
            lCombo("MP4 bitrate", &app.videoQuality, vq, 3);
            char b[64]; snprintf(b, sizeof(b), "~%.0f Mbit/s at this size", videoMbps(app.exportW, app.exportH, app.scene.fps, app.videoQuality));
            helpMarker((std::string("How much data the video gets. More = smoother gradients and no blocky backgrounds, bigger file.\n") + b +
                        "\nMaximum is close to lossless: use it if you'll edit or re-upload the video.").c_str());
        }
        helpMarker("Playblast uses your viewport settings (fast).\nHigh quality renders at 2x size with 8x AA and 4K shadows, then scales down: slower, much cleaner.");
        if (app.settings.rayTraced && app.settings.mode == 0) {
            lSliderInt("Ray traced samples", &app.settings.rtRenderSamples, 4, 2048);
            helpMarker("Samples per rendered frame. 32-64 for previews, 256+ for clean finals. Time grows with the count.");
            double ms = app.renderer.rtLastSampleMs * app.settings.rtRenderSamples * ((double)app.exportW * app.exportH) /
                        std::max(1.0, (double)app.viewportW * app.viewportH * app.settings.rtScale * app.settings.rtScale);
            int frames = std::abs(app.exportEnd - app.exportStart) + 1;
            if (app.renderer.rtLastSampleMs > 0) { leftLabel("Estimate"); ImGui::Text("~%.1f s per frame, ~%.0f min for %d frames", ms / 1000.0, ms * frames / 60000.0, frames); }
        }
        lCheckbox("Joints in renders", &app.jointsInRenders);
        helpMarker("Off: joints are only a viewport helper. On: they render too (useful for skeleton-only playblasts).");
        endSection();
    }
    if (beginSection("Turnaround sheet", false)) {
        const int viewOptions[] = { 3, 4, 5, 8 };
        const char* viewNames[] = { "3: front, side, back", "4: front, 3/4, side, back", "5: every 45 to the back", "8: all the way round" };
        int vi = 1;
        for (int i = 0; i < 4; i++) if (app.turnViews == viewOptions[i]) vi = i;
        if (lCombo("Views", &vi, viewNames, 4)) app.turnViews = viewOptions[vi];
        lCheckbox("Orthographic", &app.turnOrtho);
        helpMarker("Orthographic = no perspective, every view at the same scale, like a model sheet.");
        lSliderFloat("View width", &app.turnTileAspect, 0.3f, 1.2f, "%.2f");
        helpMarker("Width of each view compared to its height. The sheet height is the render height.");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::Button("Render turnaround")) renderTurnaround(app);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The current pose from several angles, side by side in one PNG.");
        endSection();
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// Sequencer: stitch clips on a character's track (like Unreal's Sequencer)
// ---------------------------------------------------------------------------
static int g_seqChar = 0;   // 0 the main character, k + 1 the k-th added one
static int g_seqSel = -1;
// Sequencer view: seconds at the left edge, zoom (pixels per second; 0 = fit the whole track)
static double g_seqView0 = 0, g_seqPxPerSec = 0;
static int g_seqDrag = 0;            // 1 move, 2 trim the start, 3 trim the end, 4 scrub, 5 the track's end, 6 pan
static int g_seqDragItem = -1;
static float g_seqDragX = 0;
static double g_seqDragView0 = 0;
static Scene::SeqItem g_seqDragOrig;
static double g_seqDragOrigLen = 0;
// Drop a clip at time t: onto a clip swaps it, on empty track adds one there.
static void seqAddAt(Scene& sc, int clip, double t) {
    Scene::SeqItem it;
    it.clip = clip;
    it.start = std::max(0.0, t);
    it.blend = 0;
    sc.sequence.push_back(it);
    g_seqSel = (int)sc.sequence.size() - 1;
    sc.sequenceOn = true;
}
static void seqSort(Scene& sc) {
    std::vector<int> order(sc.sequence.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = (int)i;
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return sc.sequence[a].start < sc.sequence[b].start; });
    std::vector<Scene::SeqItem> s2;
    int sel = -1;
    for (size_t k = 0; k < order.size(); k++) { s2.push_back(sc.sequence[order[k]]); if (order[k] == g_seqSel) sel = (int)k; }
    sc.sequence.swap(s2);
    g_seqSel = sel;
}
static void sequencerWindow(App& app) {
    if (!app.showSequencer) return;
    if (!ImGui::Begin(IL(IC_PLAY, "Sequencer###sequencer"), &app.showSequencer)) { ImGui::End(); return; }
    const float fs = ImGui::GetFontSize();
    ImGuiIO& io = ImGui::GetIO();
    Scene& root = app.scene;
    if (app.selKind == App::SelExtra && app.selIndex >= 0) g_seqChar = app.selIndex + 1;
    if (app.selKind == App::SelCharacter) g_seqChar = 0;
    if (g_seqChar > (int)root.extras.size() || (g_seqChar > 0 && (!root.extras[g_seqChar - 1].scene || root.extras[g_seqChar - 1].removed))) g_seqChar = 0;
    Scene& sc = g_seqChar == 0 ? root : *root.extras[g_seqChar - 1].scene;
    sc.updateSequence();   // lays out clips from old files that have no start yet
    if (g_seqSel >= (int)sc.sequence.size()) g_seqSel = -1;
    bool changed = false;
    const double fps = std::max(1.0, root.fps);
    auto snapFrame = [&](double t) { return std::round(t * fps) / fps; };
    // header: whose track, on / off, length, view
    {
        std::string who = g_seqChar == 0 ? (root.displayName.empty() ? std::string("Character") : root.displayName) : root.extras[g_seqChar - 1].name;
        ImGui::SetNextItemWidth(fs * 11);
        if (ImGui::BeginCombo("##seqchar", who.c_str())) {
            if (ImGui::Selectable(root.displayName.empty() ? "Character" : root.displayName.c_str(), g_seqChar == 0)) { g_seqChar = 0; g_seqSel = -1; }
            for (int k = 0; k < (int)root.extras.size(); k++) {
                if (root.extras[k].removed) continue;
                ImGui::PushID(k);
                if (ImGui::Selectable(root.extras[k].name.c_str(), g_seqChar == k + 1)) { g_seqChar = k + 1; g_seqSel = -1; }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Checkbox("Play the sequence", &sc.sequenceOn)) { changed = true; app.playStart = app.playEnd = -1; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("On: this character plays the clips on the track.\nOff: it plays the single clip picked in the Timeline.");
        ImGui::SameLine();
        int lenF = (int)std::lround(std::max(sc.sequenceLength(), sc.sequenceRange) * fps);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Length");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(fs * 5.5f);
        if (ImGui::DragInt("##seqlen", &lenF, 1.0f, 1, 100000, "%d f")) { sc.sequenceRange = lenF / fps; changed = true; app.playStart = app.playEnd = -1; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("The track's length in frames. Make it longer to leave room,\nor drag the end marker on the track. It never cuts clips off.");
        ImGui::SameLine();
        if (ImGui::Button("Fit")) { g_seqPxPerSec = 0; g_seqView0 = 0; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Show the whole track.\nZoom: Ctrl + mouse wheel. Scroll: mouse wheel or middle-drag.");
        ImGui::SameLine();
        if (ImGui::Button("Import animation...")) { if (g_seqChar == 0) importAnimationDialog(app); else importAnimationForDialog(app, g_seqChar - 1); }
    }
    // clip palette: click to add at the end, or drag onto the track (onto a clip to swap it)
    {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Clips");
        const float right = ImGui::GetWindowContentRegionMax().x + ImGui::GetWindowPos().x;
        for (int c = 0; c < (int)sc.clips.size(); c++) {
            ImGui::PushID(c);
            float w = ImGui::CalcTextSize(sc.clips[c].name.c_str()).x + ImGui::GetStyle().FramePadding.x * 2;
            ImGui::SameLine();
            if (ImGui::GetCursorScreenPos().x + w > right) ImGui::NewLine();
            if (ImGui::Button(sc.clips[c].name.c_str())) {
                seqAddAt(sc, c, sc.sequenceLength());
                changed = true;
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Click: add it at the end.\nDrag: drop it anywhere on the track, or onto a clip to swap that clip.");
            if (ImGui::BeginDragDropSource()) {
                ClipPayload pl{ &sc, c };
                ImGui::SetDragDropPayload("STAGER_CLIP", &pl, sizeof(pl));
                ImGui::TextUnformatted(sc.clips[c].name.c_str());
                ImGui::EndDragDropSource();
            }
            ImGui::PopID();
        }
        if (sc.clips.empty()) { ImGui::SameLine(); ImGui::TextDisabled("none yet: import an animation"); }
    }
    // the track
    const double clipsEnd = sc.sequenceLength();
    const double trackEnd = std::max(clipsEnd, sc.sequenceRange);
    const double viewLen = std::max(1.0, trackEnd * 1.15 + 0.5);
    const float rulerH = fs * 1.3f, laneH = fs * 2.6f;
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float width = std::max(100.0f, ImGui::GetContentRegionAvail().x);
    if (g_seqPxPerSec <= 0) g_seqView0 = 0;
    const double pps = g_seqPxPerSec > 0 ? g_seqPxPerSec : width / viewLen;
    ImGui::InvisibleButton("##track", ImVec2(width, rulerH + laneH), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    auto xOf = [&](double t) { return p0.x + (float)((t - g_seqView0) * pps); };
    auto tOf = [&](float x) { return g_seqView0 + (x - p0.x) / pps; };
    const float ty = p0.y + rulerH, by = ty + laneH;
    dl->PushClipRect(p0, ImVec2(p0.x + width, by), true);
    dl->AddRectFilled(ImVec2(p0.x, ty), ImVec2(p0.x + width, by), IM_COL32(32, 32, 36, 255), 4);
    // beyond the end: darker
    {
        float xe = xOf(trackEnd);
        if (xe < p0.x + width) dl->AddRectFilled(ImVec2(std::max(p0.x, xe), ty), ImVec2(p0.x + width, by), IM_COL32(20, 20, 22, 255));
    }
    // ruler (frames)
    {
        double f0 = std::max(0.0, std::floor(tOf(p0.x) * fps)), f1 = std::ceil(tOf(p0.x + width) * fps);
        int step = 1;
        while (pps / fps * step < fs * 3.5f) step = step < 5 ? 5 : step * 2;
        for (int f = (int)(f0 / step) * step; f <= (int)f1; f += step) {
            float x = xOf(f / fps);
            dl->AddLine(ImVec2(x, ty - fs * 0.35f), ImVec2(x, ty), IM_COL32(140, 140, 150, 255));
            dl->AddLine(ImVec2(x, ty), ImVec2(x, by), IM_COL32(255, 255, 255, 10));
            char b[16]; snprintf(b, sizeof(b), "%d", f);
            dl->AddText(ImVec2(x + 2, p0.y), IM_COL32(150, 150, 160, 255), b);
        }
    }
    // hover: which clip and which part (edges trim)
    const float edge = std::max(5.0f, fs * 0.4f);
    int hoverItem = -1, hoverPart = 0;   // 1 body, 2 left edge, 3 right edge
    const ImVec2 mp = io.MousePos;
    if (hovered && mp.y >= ty) {
        for (int i = (int)sc.sequence.size() - 1; i >= 0 && hoverItem < 0; i--) {
            float x0 = xOf(sc.seqItemStart(i)), x1 = xOf(sc.seqItemStart(i) + sc.seqItemLength(i));
            if (mp.x >= x0 - 2 && mp.x <= x1 + 2) {
                hoverItem = i;
                hoverPart = (mp.x - x0 < edge && x1 - x0 > edge * 3) ? 2 : (x1 - mp.x < edge && x1 - x0 > edge * 3) ? 3 : 1;
            }
        }
    }
    const float endX = xOf(trackEnd);
    const bool hoverEnd = hovered && hoverItem < 0 && std::fabs(mp.x - endX) < edge;
    // clips
    static const ImU32 cols[4] = { IM_COL32(70, 120, 200, 255), IM_COL32(200, 120, 60, 255), IM_COL32(80, 160, 110, 255), IM_COL32(160, 90, 180, 255) };
    for (int i = 0; i < (int)sc.sequence.size(); i++) {
        const Scene::SeqItem& it = sc.sequence[i];
        double st = sc.seqItemStart(i), l = sc.seqItemLength(i);
        float x0 = xOf(st), x1 = xOf(st + l);
        ImU32 c = cols[(it.clip < 0 ? 0 : it.clip) % 4];
        dl->AddRectFilled(ImVec2(x0, ty + 3), ImVec2(x1, by - 3), c, 5);
        for (int k = 1; k < it.loops; k++) {   // loop seams
            float xs = xOf(st + l * k / it.loops);
            dl->AddLine(ImVec2(xs, ty + 6), ImVec2(xs, by - 6), IM_COL32(0, 0, 0, 90));
        }
        if (i == hoverItem && hoverPart >= 2) {
            float xe = hoverPart == 2 ? x0 : x1;
            dl->AddRectFilled(ImVec2(xe - 3, ty + 3), ImVec2(xe + 3, by - 3), IM_COL32(255, 255, 255, 120), 2);
        }
        if (i == g_seqSel) dl->AddRect(ImVec2(x0, ty + 2), ImVec2(x1, by - 2), IM_COL32(255, 170, 40, 255), 5, 0, 2.0f);
        std::string name = (it.clip >= 0 && it.clip < (int)sc.clips.size()) ? sc.clips[it.clip].name : "?";
        if (it.loops > 1) name += "  x" + std::to_string(it.loops);
        dl->PushClipRect(ImVec2(x0 + 4, ty), ImVec2(std::max(x0 + 4, x1 - 2), by), true);
        dl->AddText(ImVec2(x0 + 6, ty + laneH * 0.5f - fs * 0.5f), IM_COL32(255, 255, 255, 235), name.c_str());
        dl->PopClipRect();
    }
    // overlaps: they crossfade there
    for (int i = 0; i < (int)sc.sequence.size(); i++)
        for (int j = 0; j < (int)sc.sequence.size(); j++) {
            if (i == j) continue;
            double a0 = sc.seqItemStart(i), a1 = a0 + sc.seqItemLength(i), b0 = sc.seqItemStart(j), b1 = b0 + sc.seqItemLength(j);
            if (!(b0 > a0 || (b0 == a0 && j > i)) || b0 >= a1) continue;   // j starts inside i
            float x0 = xOf(b0), x1 = xOf(std::min(a1, b1));
            dl->AddRectFilled(ImVec2(x0, ty + 3), ImVec2(x1, by - 3), IM_COL32(255, 255, 255, 45));
            dl->AddLine(ImVec2(x0, by - 4), ImVec2(x1, ty + 4), IM_COL32(255, 255, 255, 150), 1.5f);
            if (x1 - x0 > fs * 2.5f) {
                char b[24]; snprintf(b, sizeof(b), "%d f", (int)std::lround((std::min(a1, b1) - b0) * fps));
                dl->AddText(ImVec2(x0 + 3, by - fs - 3), IM_COL32(255, 255, 255, 200), b);
            }
        }
    if (sc.sequence.empty())
        dl->AddText(ImVec2(p0.x + 10, ty + laneH * 0.5f - fs * 0.5f), IM_COL32(150, 150, 160, 255), "Click a clip above or drag it here: walk, then run, then jump...");
    // the track's end marker (drag to make room)
    dl->AddLine(ImVec2(endX, p0.y), ImVec2(endX, by), hoverEnd || g_seqDrag == 5 ? IM_COL32(255, 255, 255, 230) : IM_COL32(200, 200, 210, 140), 2.0f);
    dl->AddTriangleFilled(ImVec2(endX - 5, p0.y), ImVec2(endX + 5, p0.y), ImVec2(endX, p0.y + 7), IM_COL32(200, 200, 210, 200));
    // playhead
    {
        float x = xOf(app.time);
        dl->AddLine(ImVec2(x, p0.y), ImVec2(x, by), IM_COL32(255, 160, 40, 255), 2.0f);
    }
    // a clip being dragged in: show where it lands
    bool dropOk = false;
    if (const ImGuiPayload* pl = ImGui::GetDragDropPayload()) {
        if (pl->IsDataType("STAGER_CLIP") && hovered) {
            const ClipPayload* cp = (const ClipPayload*)pl->Data;
            dropOk = cp->scene == &sc;
            if (dropOk) {
                if (hoverItem >= 0) {
                    float x0 = xOf(sc.seqItemStart(hoverItem)), x1 = xOf(sc.seqItemStart(hoverItem) + sc.seqItemLength(hoverItem));
                    dl->AddRect(ImVec2(x0, ty + 1), ImVec2(x1, by - 1), IM_COL32(255, 255, 255, 255), 5, 0, 2.5f);
                    dl->AddText(ImVec2(x0 + 6, p0.y), IM_COL32(255, 255, 255, 255), "swap");
                } else {
                    float x = xOf(snapFrame(std::max(0.0, tOf(mp.x))));
                    dl->AddLine(ImVec2(x, ty), ImVec2(x, by), IM_COL32(255, 255, 255, 255), 2.0f);
                }
            }
        }
    }
    dl->PopClipRect();
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("STAGER_CLIP")) {
            const ClipPayload* cp = (const ClipPayload*)pl->Data;
            if (cp->scene == &sc && cp->clip >= 0 && cp->clip < (int)sc.clips.size()) {
                if (hoverItem >= 0) {   // swap the clip, keep its place
                    Scene::SeqItem& it = sc.sequence[hoverItem];
                    it.clip = cp->clip; it.trimIn = it.trimOut = 0;
                    g_seqSel = hoverItem;
                } else {
                    double t = snapFrame(std::max(0.0, tOf(mp.x)));
                    for (int i = 0; i < (int)sc.sequence.size(); i++) {   // close to a clip's end: butt up against it
                        double e = sc.seqItemStart(i) + sc.seqItemLength(i);
                        if (std::fabs(xOf(e) - mp.x) < fs) t = e;
                    }
                    seqAddAt(sc, cp->clip, t);
                }
                seqSort(sc);
                sc.sequenceOn = true;
                changed = true;
            }
        }
        ImGui::EndDragDropTarget();
    }
    // cursors
    if (g_seqDrag == 2 || g_seqDrag == 3 || g_seqDrag == 5 || (g_seqDrag == 0 && ((hoverItem >= 0 && hoverPart >= 2) || hoverEnd))) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    else if (g_seqDrag == 1 || (g_seqDrag == 0 && hoverItem >= 0)) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    // zoom and scroll
    if (hovered && io.MouseWheel != 0) {
        if (io.KeyCtrl) {
            double tm = tOf(mp.x);
            double np = std::clamp(pps * std::pow(1.2, io.MouseWheel), 2.0, 4000.0);
            g_seqPxPerSec = np;
            g_seqView0 = std::max(0.0, tm - (mp.x - p0.x) / np);
        } else if (g_seqPxPerSec > 0) {
            g_seqView0 = std::max(0.0, g_seqView0 - io.MouseWheel * width * 0.15 / pps);
        }
    }
    if (hovered && io.MouseWheelH != 0 && g_seqPxPerSec > 0) g_seqView0 = std::max(0.0, g_seqView0 + io.MouseWheelH * width * 0.15 / pps);
    // start a drag
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
        g_seqDrag = 6; g_seqDragX = mp.x; g_seqDragView0 = g_seqView0;
        if (g_seqPxPerSec <= 0) g_seqPxPerSec = pps;
    } else if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        g_seqDragX = mp.x;
        if (hoverItem >= 0 && mp.y >= ty) {
            g_seqDrag = hoverPart;
            g_seqDragItem = hoverItem;
            g_seqSel = hoverItem;
            g_seqDragOrig = sc.sequence[hoverItem];
            g_seqDragOrig.start = sc.seqItemStart(hoverItem);
            g_seqDragOrigLen = sc.seqItemLength(hoverItem);
        } else if (hoverEnd) {
            g_seqDrag = 5;
        } else {
            g_seqDrag = 4;
            if (mp.y >= ty) g_seqSel = -1;
        }
    }
    // dragging
    if (g_seqDrag && (active || ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Middle))) {
        const double dt = (mp.x - g_seqDragX) / pps;
        const bool moved = std::fabs(mp.x - g_seqDragX) > 2;
        if (g_seqDrag == 6) g_seqView0 = std::max(0.0, g_seqDragView0 - dt);
        else if (g_seqDrag == 4) {
            if (!sc.sequence.empty()) {
                if (!sc.sequenceOn) { sc.sequenceOn = true; changed = true; }
                app.time = std::clamp(snapFrame(tOf(mp.x)), 0.0, trackEnd);
                app.playing = false;
            }
        } else if (g_seqDrag == 5) {
            double e = snapFrame(std::max(1.0 / fps, tOf(mp.x)));
            if (std::fabs(e - sc.sequenceRange) > 1e-9) { sc.sequenceRange = e; changed = true; app.playStart = app.playEnd = -1; }
        } else if (moved && g_seqDragItem >= 0 && g_seqDragItem < (int)sc.sequence.size()) {
            Scene::SeqItem& it = sc.sequence[g_seqDragItem];
            const Scene::SeqItem& o = g_seqDragOrig;
            const double full = sc.clipLength(o.clip);
            const double oOut = o.trimOut > 0 ? std::min(o.trimOut, full) : full;
            const double rate = std::max(0.05f, o.speed) / std::max(1, o.loops);   // clip seconds per track second
            const double minLen = 1.0 / fps;
            // snapping: to 0, the playhead and other clips' edges (within a few pixels); always to whole frames
            std::vector<double> marks = { 0.0, app.time };
            for (int i = 0; i < (int)sc.sequence.size(); i++) if (i != g_seqDragItem) { marks.push_back(sc.seqItemStart(i)); marks.push_back(sc.seqItemStart(i) + sc.seqItemLength(i)); }
            auto snapEdge = [&](double t, double& best) {   // returns the correction to land on a mark
                for (double m : marks) { double d = m - t; if (std::fabs(d * pps) < fs * 0.6f && std::fabs(d) < std::fabs(best)) best = d; }
            };
            const bool noSnap = io.KeyAlt;
            if (g_seqDrag == 1) {
                double s = std::max(0.0, o.start + dt);
                if (!noSnap) {
                    double best = 1e9;
                    snapEdge(s, best); snapEdge(s + g_seqDragOrigLen, best);
                    if (best < 1e8) s += best; else s = snapFrame(s);
                } else s = snapFrame(s);
                it.start = std::max(0.0, s);
            } else if (g_seqDrag == 2) {   // trim the start: the right end stays put
                double e = o.start + g_seqDragOrigLen;
                double s = o.start + dt;
                if (!noSnap) { double best = 1e9; snapEdge(s, best); s = best < 1e8 ? s + best : snapFrame(s); } else s = snapFrame(s);
                s = std::clamp(s, std::max(0.0, o.start - o.trimIn / rate), e - minLen);
                it.trimIn = std::clamp(o.trimIn + (s - o.start) * rate, 0.0, oOut - minLen);
                it.start = s;
            } else if (g_seqDrag == 3) {   // trim the end
                double e = o.start + g_seqDragOrigLen + dt;
                if (!noSnap) { double best = 1e9; snapEdge(e, best); e = best < 1e8 ? e + best : snapFrame(e); } else e = snapFrame(e);
                e = std::clamp(e, o.start + minLen, o.start + (full - o.trimIn) / rate);
                double out = o.trimIn + (e - o.start) * rate;
                it.trimOut = out >= full - 1e-6 ? 0.0 : out;
            }
            changed = true;
        }
    }
    if (g_seqDrag && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
        if (g_seqDrag >= 1 && g_seqDrag <= 3) { seqSort(sc); changed = true; }
        g_seqDrag = 0; g_seqDragItem = -1;
    }
    // right-click a clip
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && hoverItem >= 0) { g_seqSel = hoverItem; ImGui::OpenPopup("##seqitem"); }
    if (ImGui::BeginPopup("##seqitem")) {
        if (g_seqSel >= 0 && g_seqSel < (int)sc.sequence.size()) {
            Scene::SeqItem& it = sc.sequence[g_seqSel];
            if (ImGui::BeginMenu("Change clip")) {
                for (int c = 0; c < (int)sc.clips.size(); c++) {
                    ImGui::PushID(c);
                    if (ImGui::MenuItem(sc.clips[c].name.c_str(), nullptr, it.clip == c)) { it.clip = c; it.trimIn = it.trimOut = 0; changed = true; }
                    ImGui::PopID();
                }
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Snap to the clip before")) {
                double e = 0;
                for (int i = 0; i < (int)sc.sequence.size(); i++)
                    if (i != g_seqSel && sc.seqItemStart(i) < sc.seqItemStart(g_seqSel) + 1e-9) e = std::max(e, sc.seqItemStart(i) + sc.seqItemLength(i));
                it.start = e; seqSort(sc); changed = true;
            }
            if (ImGui::MenuItem("Duplicate")) {
                Scene::SeqItem d = it;
                d.start = sc.seqItemStart(g_seqSel) + sc.seqItemLength(g_seqSel);
                sc.sequence.push_back(d);
                g_seqSel = (int)sc.sequence.size() - 1;
                seqSort(sc); changed = true;
            }
            if (ImGui::MenuItem("Reset trim")) { it.trimIn = it.trimOut = 0; changed = true; }
            ImGui::Separator();
            if (ImGui::MenuItem("Remove", "Del")) { sc.sequence.erase(sc.sequence.begin() + g_seqSel); g_seqSel = -1; changed = true; }
        }
        ImGui::EndPopup();
    }
    // ---- Cameras lane (Unreal's Camera Cuts track): which camera we look through, cut by cut
    {
        auto camName = [&](int c) -> std::string {
            if (c >= 1000) return c - 1000 < (int)app.scene.cameras.size() ? app.scene.cameras[c - 1000].name : std::string("(missing)");
            if (c >= 0) return c < (int)app.userCameras.size() ? app.userCameras[c].name : std::string("(missing)");
            return "Perspective";
        };
        static int cutDrag = -1, cutSel = -1; static float cutGrab = 0; static double cutMenuT = 0;
        if (cutSel >= (int)app.cuts.size()) cutSel = -1;
        const float camH = fs * 1.9f;
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Cameras");
        ImGui::SameLine();
        if (ImGui::Checkbox("Use cuts", &app.useCuts)) app.timeJumped = true;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("On: playing / scrubbing switches cameras at each cut.");
        ImGui::SameLine(); ImGui::TextDisabled("right-click the lane: cut to a camera here; drag a cut to move it");
        const ImVec2 c0 = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##camlane", ImVec2(width, camH), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        const bool lh = ImGui::IsItemHovered();
        auto cxOf = [&](double t) { return c0.x + (float)((t - g_seqView0) * pps); };
        auto ctOf = [&](float x) { return g_seqView0 + (x - c0.x) / pps; };
        dl->PushClipRect(c0, ImVec2(c0.x + width, c0.y + camH), true);
        dl->AddRectFilled(c0, ImVec2(c0.x + width, c0.y + camH), IM_COL32(28, 30, 34, 255), 4);
        std::vector<int> order(app.cuts.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = (int)i;
        std::sort(order.begin(), order.end(), [&](int a, int b) { return app.cuts[a].frame < app.cuts[b].frame; });
        const double endT = std::max(trackEnd, app.scene.timeEnd());
        int hoverCut = -1;
        static const ImU32 camCols[5] = { IM_COL32(60, 150, 190, 255), IM_COL32(190, 120, 60, 255), IM_COL32(110, 170, 90, 255), IM_COL32(170, 90, 170, 255), IM_COL32(190, 170, 70, 255) };
        for (size_t k = 0; k < order.size(); k++) {
            const App::Cut& c = app.cuts[order[k]];
            const double t0 = c.frame / fps, t1 = k + 1 < order.size() ? app.cuts[order[k + 1]].frame / fps : endT;
            const float x0 = cxOf(t0), x1 = std::max(cxOf(t1), x0 + 4);
            const ImU32 col = camCols[(c.cam + 1 + 5000) % 5];
            dl->AddRectFilled(ImVec2(x0, c0.y + 2), ImVec2(x1 - 1, c0.y + camH - 2), app.useCuts ? col : IM_COL32(70, 72, 80, 255), 4);
            if (order[k] == cutSel) dl->AddRect(ImVec2(x0, c0.y + 1), ImVec2(x1 - 1, c0.y + camH - 1), IM_COL32(255, 170, 40, 255), 4, 0, 2.0f);
            dl->AddLine(ImVec2(x0, c0.y), ImVec2(x0, c0.y + camH), IM_COL32(255, 255, 255, 200), 2.0f);
            dl->PushClipRect(ImVec2(x0 + 3, c0.y), ImVec2(std::max(x0 + 3, x1 - 3), c0.y + camH), true);
            dl->AddText(ImVec2(x0 + 6, c0.y + camH * 0.5f - fs * 0.5f), IM_COL32(255, 255, 255, 235), camName(c.cam).c_str());
            dl->PopClipRect();
            if (lh && io.MousePos.x >= x0 && io.MousePos.x < x1) hoverCut = order[k];
        }
        if (app.cuts.empty()) dl->AddText(ImVec2(c0.x + 8, c0.y + camH * 0.5f - fs * 0.5f), IM_COL32(150, 150, 160, 255), "No cuts: right-click to cut to a camera at that frame");
        { float x = cxOf(app.time); dl->AddLine(ImVec2(x, c0.y), ImVec2(x, c0.y + camH), IM_COL32(255, 160, 40, 255), 2.0f); }
        dl->PopClipRect();
        // drag a cut along (frame steps); click picks it
        if (lh && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && hoverCut >= 0) { cutSel = cutDrag = hoverCut; cutGrab = io.MousePos.x - cxOf(app.cuts[hoverCut].frame / fps); }
        if (cutDrag >= 0 && cutDrag < (int)app.cuts.size()) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                int f = (int)std::lround(ctOf(io.MousePos.x - cutGrab) * fps);
                f = std::max(0, f);
                if (f != app.cuts[cutDrag].frame) { app.cuts[cutDrag].frame = f; app.timeJumped = true; }
            } else cutDrag = -1;
        }
        if (lh && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) { cutMenuT = std::max(0.0, ctOf(io.MousePos.x)); cutSel = hoverCut; ImGui::OpenPopup("##camlanemenu"); }
        if (ImGui::BeginPopup("##camlanemenu")) {
            const int f = (int)std::lround(cutMenuT * fps);
            ImGui::TextDisabled("Frame %d", f);
            auto cutTo = [&](int cam) {
                bool done = false;
                for (App::Cut& c : app.cuts) if (c.frame == f) { c.cam = cam; done = true; }
                if (!done) app.cuts.push_back({ f, cam });
                app.useCuts = true; app.timeJumped = true;
            };
            if (ImGui::BeginMenu("Cut to camera here")) {
                if (ImGui::MenuItem("Perspective")) cutTo(-1);
                for (int k = 0; k < (int)app.userCameras.size(); k++) { ImGui::PushID(k); if (ImGui::MenuItem(app.userCameras[k].name.c_str())) cutTo(k); ImGui::PopID(); }
                for (int k = 0; k < (int)app.scene.cameras.size(); k++) { ImGui::PushID(1000 + k); if (ImGui::MenuItem((app.scene.cameras[k].name + " (file)").c_str())) cutTo(1000 + k); ImGui::PopID(); }
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("New camera from the view + cut here")) {
                addCameraFromView(app);
                const int k = (int)app.userCameras.size() - 1;
                cutTo(k);
                setViewCam(app, k, false);
                app.useCuts = true;
            }
            if (cutSel >= 0 && cutSel < (int)app.cuts.size()) {
                ImGui::Separator();
                if (ImGui::BeginMenu("Change this shot's camera")) {
                    App::Cut& c = app.cuts[cutSel];
                    if (ImGui::MenuItem("Perspective", nullptr, c.cam == -1)) { c.cam = -1; app.timeJumped = true; }
                    for (int k = 0; k < (int)app.userCameras.size(); k++) { ImGui::PushID(k); if (ImGui::MenuItem(app.userCameras[k].name.c_str(), nullptr, c.cam == k)) { c.cam = k; app.timeJumped = true; } ImGui::PopID(); }
                    for (int k = 0; k < (int)app.scene.cameras.size(); k++) { ImGui::PushID(1000 + k); if (ImGui::MenuItem((app.scene.cameras[k].name + " (file)").c_str(), nullptr, c.cam == 1000 + k)) { c.cam = 1000 + k; app.timeJumped = true; } ImGui::PopID(); }
                    ImGui::EndMenu();
                }
                if (ImGui::MenuItem("Go to this cut")) { app.time = app.cuts[cutSel].frame / fps; app.playing = false; app.timeJumped = true; }
                if (ImGui::MenuItem("Delete this cut")) { app.cuts.erase(app.cuts.begin() + cutSel); cutSel = -1; app.timeJumped = true; }
            }
            ImGui::EndPopup();
        }
        if (cutSel >= 0 && lh && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) { app.cuts.erase(app.cuts.begin() + cutSel); cutSel = -1; app.timeJumped = true; }
    }
    if (g_seqSel >= 0 && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
        sc.sequence.erase(sc.sequence.begin() + g_seqSel); g_seqSel = -1; changed = true;
    }
    // the selected clip's settings
    if (g_seqSel >= 0 && g_seqSel < (int)sc.sequence.size()) {
        Scene::SeqItem& it = sc.sequence[g_seqSel];
        const double clipLen = sc.clipLength(it.clip);
        const int clipFrames = (int)std::lround(clipLen * fps);
        ImGui::Spacing();
        ImGui::SetNextItemWidth(fs * 11);
        if (ImGui::BeginCombo("##seqclip", (it.clip >= 0 && it.clip < (int)sc.clips.size()) ? sc.clips[it.clip].name.c_str() : "?")) {
            for (int c = 0; c < (int)sc.clips.size(); c++) { ImGui::PushID(c); if (ImGui::Selectable(sc.clips[c].name.c_str(), it.clip == c)) { it.clip = c; it.trimIn = it.trimOut = 0; changed = true; } ImGui::PopID(); }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Swap in another animation, in the same place");
        ImGui::SameLine();
        int st = (int)std::lround(sc.seqItemStart(g_seqSel) * fps);
        ImGui::SetNextItemWidth(fs * 5.0f);
        if (ImGui::DragInt("##start", &st, 0.3f, 0, 100000, "at %d")) { it.start = st / fps; changed = true; }
        if (ImGui::IsItemDeactivatedAfterEdit()) seqSort(sc);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("The frame it starts on (or drag the clip on the track)");
        ImGui::SameLine();
        int in = (int)std::lround(it.trimIn * fps), out = it.trimOut > 0 ? (int)std::lround(it.trimOut * fps) : clipFrames;
        ImGui::SetNextItemWidth(fs * 4.5f);
        if (ImGui::DragInt("##in", &in, 0.3f, 0, std::max(0, out - 1), "in %d")) { it.trimIn = in / fps; changed = true; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Trim: the clip's first frame used (or drag the clip's left edge)");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(fs * 4.5f);
        if (ImGui::DragInt("##out", &out, 0.3f, in + 1, std::max(in + 1, clipFrames), "out %d")) { it.trimOut = out >= clipFrames ? 0.0 : out / fps; changed = true; }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Trim: the clip's last frame used (or drag the clip's right edge)");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(fs * 4.5f);
        if (ImGui::DragFloat("##speed", &it.speed, 0.01f, 0.1f, 4.0f, "%.2fx")) changed = true;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Playback speed of this clip");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(fs * 4.0f);
        if (ImGui::DragInt("##loops", &it.loops, 0.1f, 1, 50, "x%d")) changed = true;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Repeat it (a walk cycle 4 times...)");
        ImGui::SameLine();
        if (ImGui::Checkbox("Continue", &it.matchRoot)) changed = true;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Carry on from where the character is (loops and the clip before),\ninstead of snapping back to where the clip was made.");
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove")) { sc.sequence.erase(sc.sequence.begin() + g_seqSel); g_seqSel = -1; changed = true; }
    } else if (!sc.sequence.empty())
        ImGui::TextDisabled("Drag clips to move them, drag their edges to trim. Overlap two clips to blend between them. Right-click a clip for more.");
    if (changed) { app.timeJumped = true; clearSimCache(app); if (g_seqDrag == 0) app.playStart = app.playEnd = -1; }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// Physics
// ---------------------------------------------------------------------------
// Pin the top of a cloth mesh (capes, flags, skirts at the waist): the highest points become black.
static void pinClothTop(App& app, int mi, float fraction) {
    Mesh& m = app.scene.meshes[mi];
    if (m.vertices.empty()) return;
    pushGeoUndo(app, mi, "pin top");
    float y0 = 1e30f, y1 = -1e30f;
    for (const Vertex& v : m.vertices) { y0 = std::min(y0, v.pos[1]); y1 = std::max(y1, v.pos[1]); }
    const int was = app.paint.target;
    app.paint.target = 0;
    for (size_t v = 0; v < m.vertices.size(); v++) if (m.vertices[v].pos[1] >= y1 - (y1 - y0) * fraction) setPaintWeight(app, mi, v, 0.0f);
    app.paint.target = was;
    app.physics.markDirty();
}
#include "RigUI.inc"
#include "RigBuild.inc"
#include "PhysUI.inc"

// F (Maya): frame what's selected - components in a component mode, the selected mesh(es), a rig
// control - or everything when nothing is. A frames everything.
static void frameSelected(App& app) {
    Vec3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
    bool any = false;
    auto grow = [&](const Vec3& p) { mn = vmin(mn, p); mx = vmax(mx, p); any = true; };
    if (msOn() && g_ms.mode > 0) {
        std::set<int> sel = msSelPoints();
        if (!sel.empty()) { std::vector<Vec3> wp; msWorld(app, wp); for (int p : sel) if (p >= 0 && p < (int)wp.size()) grow(wp[p]); }
    }
    if (!any && g_rig.sel >= 0 && g_rig.sel < (int)g_ctrlWorld.size()) {
        Vec3 p = g_ctrlWorld[g_rig.sel].translation();
        grow(p - Vec3(0.25f, 0.25f, 0.25f)); grow(p + Vec3(0.25f, 0.25f, 0.25f));
    }
    if (!any && app.selKind == App::SelMesh) {
        std::vector<int> ms;
        if (app.multiKind == App::GroupMeshes && app.multi.size() > 1) ms = app.multi; else ms.push_back(app.selIndex);
        std::vector<Vec3> pts;
        for (int mi : ms) { meshWorldPoints(app, mi, pts); for (const Vec3& p : pts) grow(p); }
    }
    if (!any && app.selKind == App::SelLight && app.selIndex >= 0 && app.selIndex < app.settings.lightCount) {
        const ExtraLight& l = app.settings.lights[app.selIndex];
        if (l.type != LightDirectional) { Vec3 p(l.pos[0], l.pos[1], l.pos[2]); grow(p - Vec3(0.3f, 0.3f, 0.3f)); grow(p + Vec3(0.3f, 0.3f, 0.3f)); }
    }
    if (any) frameBox(app, mn, mx); else frameCamera(app);
}

static void physicsWindow(App& app) {
    if (!app.showPhysics) return;
    if (!ImGui::Begin(IL(IC_BOLT, "Physics###physics"), &app.showPhysics)) { ImGui::End(); return; }
    Physics& ph = app.physics;
    PhysicsSettings& p = ph.settings;
    if (ph.clothMeshes.size() < app.scene.meshes.size()) ph.clothMeshes.resize(app.scene.meshes.size()); ph.meshColliders.resize(app.scene.meshes.size(), 0);
    // ---- on / off, reset, bake: one row
    if (ImGui::Checkbox("Simulate", &p.enabled)) app.timeJumped = true;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Secondary motion: cloth and swinging joints (hair, tails).");
    ImGui::SameLine();
    ImGui::Checkbox("Live", &p.simulateWhilePaused);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Keep simulating while paused, so you can drag things (Ctrl + drag) and watch it react.");
    ImGui::SameLine();
    if (ImGui::Button("Reset")) app.timeJumped = true;
    ImGui::SameLine();
    if (app.bake.active) {
        if (ImGui::Button("Stop")) { app.bake.frame = app.bake.last + 1; stepBake(app); }
    } else {
        const bool can = app.scene.currentClip >= 0 && p.enabled;
        ImGui::BeginDisabled(!can);
        if (ImGui::Button("Bake")) startBake(app);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip(can ? "Simulate the whole clip once; playback then replays it (smooth, the same every time)." : "Needs an animation and Simulate on.");
        ImGui::SameLine();
        ImGui::BeginDisabled(app.simCache.frames.empty());
        if (ImGui::Button("Clear")) clearSimCache(app);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Throw away the baked / cached frames");
    }
    if (app.bake.active) {
        const int first = frameOf(app, app.scene.timeBegin()), last = frameOf(app, app.scene.timeEnd());
        char buf[64]; snprintf(buf, sizeof(buf), "Baking frame %d / %d", app.bake.frame, last);
        ImGui::ProgressBar((float)(app.bake.frame - first) / std::max(1, last - first + 1), ImVec2(-1, 0), buf);
    }
    {   // presets (feel of everything at once)
        static const char* presets[] = { "Default", "Light & floaty", "Heavy", "Windy", "Ragdoll: limp", "Ragdoll: stiff" };
        static int last = -1;
        if (lBeginCombo("Preset", last >= 0 ? presets[last] : "Choose...")) {
            for (int i = 0; i < 6; i++) if (ImGui::Selectable(presets[i], last == i)) {
                last = i;
                PhysicsSettings d;
                switch (i) {
                case 0: { bool en = p.enabled, sh = p.showColliders; char kw[sizeof(p.springKeywords)]; std::memcpy(kw, p.springKeywords, sizeof(kw)); p = d; p.enabled = en; p.showColliders = sh; std::memcpy(p.springKeywords, kw, sizeof(kw)); g_rd.limitScale = 1; g_rd.damping = 0.02f; break; }
                case 1: p.gravity = 5.0f; p.clothDamping = 0.01f; p.springStiffness = 0.08f; p.springDamping = 0.06f; p.springGravity = 0.4f; break;
                case 2: p.gravity = 14.0f; p.clothBend = 0.5f; p.clothDamping = 0.05f; p.springStiffness = 0.3f; p.springDamping = 0.2f; break;
                case 3: p.windStrength = 8.0f; p.windTurbulence = 0.7f; break;
                case 4: g_rd.limitScale = 1.4f; g_rd.damping = 0.01f; g_rd.selfCollision = true; g_rd.cache.clear(); break;
                case 5: g_rd.limitScale = 0.6f; g_rd.damping = 0.06f; g_rd.selfCollision = true; g_rd.cache.clear(); break;
                }
                ph.markDirty(); app.timeJumped = true;
            }
            ImGui::EndCombo();
        }
    }
    const int clothN = ph.clothCount(), chainN = ph.springChainCount();
    if (clothN == 0 && chainN == 0)
        ImGui::TextWrapped("Nothing moves yet. Select a mesh and press Make it cloth, or type joint names under Hair & tails.");
    else
        ImGui::TextDisabled("%d cloth, %d swinging chains", clothN, chainN);
    ImGui::Separator();

    // ---- Cloth
    if (beginSection("Cloth")) {
        const bool meshSel = app.selKind == App::SelMesh && app.selIndex >= 0 && app.selIndex < (int)app.scene.meshes.size();
        const bool selIsCloth = meshSel && ph.clothMeshes[app.selIndex].enabled;
        if (meshSel && !selIsCloth) {
            if (ImGui::Button(("Make " + app.scene.meshes[app.selIndex].name + " cloth").c_str())) { startPaint(app, app.selIndex, 0); ph.markDirty(); }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Starts all pinned (black). Paint white where it hangs loose,\nor press Loose everywhere and pin just the top.");
        } else if (!meshSel) ImGui::TextDisabled("Select a mesh to make it cloth.");
        ImGui::TextDisabled("White = loose, black = pinned to the skin (the pins).");
        for (size_t mi = 0; mi < app.scene.meshes.size(); mi++) {
            ClothMeshSettings& cs = ph.clothMeshes[mi];
            const Mesh& mesh = app.scene.meshes[mi];
            if (mesh.colorSetNames.empty()) continue;
            bool clothSet = false;
            for (const std::string& n : mesh.colorSetNames) clothSet |= n.find("cloth") != std::string::npos;
            if (!cs.enabled && !clothSet) continue;   // (a smear mask isn't cloth)
            ImGui::PushID((int)mi);
            bool changed = false;
            if (ImGui::Checkbox("##on", &cs.enabled)) changed = true;
            ImGui::SameLine();
            if (ImGui::Selectable(mesh.name.c_str(), app.selKind == App::SelMesh && app.selIndex == (int)mi, ImGuiSelectableFlags_AllowOverlap, ImVec2(ImGui::GetContentRegionAvail().x * 0.45f, 0))) selectItem(app, App::SelMesh, (int)mi);
            ImGui::SameLine();
            if (ImGui::SmallButton(app.paint.active && app.paint.mesh == (int)mi && app.paint.target == 0 ? "Done" : "Paint")) {
                if (app.paint.active) endPaint(app); else startPaint(app, (int)mi, 0);
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Paint white (loose) and black (pinned)");
            ImGui::SameLine();
            if (ImGui::SmallButton("Pin top")) pinClothTop(app, (int)mi, 0.06f);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Pin its highest points (a cape's collar, a skirt's waist, a flag's pole)");
            changed |= lSliderFloat("Reach", &cs.maxDistance, 0.01f, 5.0f, "%.2f m");
            helpMarker("How far loose (white) points may move from where the skin puts them.");
            if (ImGui::TreeNode("Weights from Maya")) {
                if (cs.colorSet >= (int)mesh.colorSetNames.size()) cs.colorSet = 0;
                if (lBeginCombo("Colour set", mesh.colorSetNames[cs.colorSet].c_str())) {
                    for (int c = 0; c < (int)mesh.colorSetNames.size(); c++)
                        if (ImGui::Selectable(mesh.colorSetNames[c].c_str(), cs.colorSet == c)) { cs.colorSet = c; changed = true; }
                    ImGui::EndCombo();
                }
                const char* channels[] = { "Red", "Green", "Blue", "Alpha" };
                changed |= lCombo("Channel", &cs.channel, channels, 4);
                changed |= lCheckbox("Invert", &cs.invert);
                ImGui::TreePop();
            }
            if (changed) ph.markDirty();
            ImGui::PopID();
        }
        // Feel: one pick, the sliders under Advanced
        static const char* feels[] = { "Silk", "Cotton", "Denim", "Leather", "Rubber" };
        static const float fv[5][3] = { { 0.95f, 0.05f, 0.02f }, { 1.0f, 0.25f, 0.04f }, { 1.0f, 0.55f, 0.06f }, { 1.0f, 0.85f, 0.08f }, { 0.4f, 0.3f, 0.05f } };
        int feel = -1;
        for (int i = 0; i < 5; i++) if (std::fabs(p.clothStretch - fv[i][0]) < 1e-3f && std::fabs(p.clothBend - fv[i][1]) < 1e-3f && std::fabs(p.clothDamping - fv[i][2]) < 1e-3f) feel = i;
        if (lBeginCombo("Fabric", feel >= 0 ? feels[feel] : "Custom")) {
            for (int i = 0; i < 5; i++) if (ImGui::Selectable(feels[i], feel == i)) { p.clothStretch = fv[i][0]; p.clothBend = fv[i][1]; p.clothDamping = fv[i][2]; app.timeJumped = true; }
            ImGui::EndCombo();
        }
        if (ImGui::TreeNode("Advanced##cloth")) {
            lSliderFloat("Stretch##cloth", &p.clothStretch, 0.1f, 1.0f);
            helpMarker("1 = doesn't stretch. Lower = stretchy (rubber, lycra).");
            lSliderFloat("Bend##cloth", &p.clothBend, 0.0f, 1.0f);
            helpMarker("Resistance to folding. Low = silk, high = leather.");
            lSliderFloat("Damping##cloth", &p.clothDamping, 0.0f, 0.2f);
            lSliderFloat("Thickness##cloth", &p.clothThickness, 0.0f, 0.05f, "%.3f m");
            helpMarker("Gap kept between the cloth and colliders.");
            lSliderInt("Quality##cloth", &p.clothIterations, 2, 16);
            if (lSliderInt("Resolution##cloth", &p.clothMaxParticles, 100, 5000)) ph.markDirty();
            helpMarker("Most points simulated per cloth mesh; denser meshes follow a simplified one. Lower = faster.");
            ImGui::TreePop();
        }
        endSection();
    }
    // ---- Hair & tails (spring joints)
    if (beginSection("Hair & tails (joints)")) {
        lInputText("Joint names", app.springKeywordsEdit, sizeof(app.springKeywordsEdit));
        helpMarker("Joints whose names contain any of these words (and everything below them) swing.\nExample: hair, tail, cape. Separate words with commas.");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + labelWidth());
        if (ImGui::Button("Apply##keys")) { snprintf(p.springKeywords, sizeof(p.springKeywords), "%s", app.springKeywordsEdit); ph.markDirty(); }
        ImGui::SameLine();
        ImGui::TextDisabled("%d chains, %d joints", chainN, ph.springJointCount());
        if (chainN > 0 && ImGui::TreeNode("Chains found")) {
            for (const std::string& n : ph.springChainNames()) ImGui::BulletText("%s", n.c_str());
            ImGui::TreePop();
        }
        lSliderFloat("Stiffness##spring", &p.springStiffness, 0.0f, 1.0f);
        helpMarker("0 = floppy, 1 = barely leaves the animation.");
        lSliderFloat("Bounce##spring", &p.springDamping, 0.0f, 0.5f, "%.2f");
        helpMarker("How quickly swinging dies down. Higher = less bouncy.");
        if (ImGui::TreeNode("Advanced##spring")) {
            lSliderFloat("Gravity##spring", &p.springGravity, 0.0f, 2.0f, "%.2fx");
            lSliderFloat("Thickness##spring", &p.springRadius, 0.0f, 0.1f, "%.3f m");
            helpMarker("Collision radius of the swinging joints (keeps hair outside the head).");
            ImGui::TreePop();
        }
        endSection();
    }
    // ---- Colliders
    if (beginSection("Colliders", false)) {
        if (lCheckbox("Body (automatic)", &p.bodyColliders)) ph.markDirty();
        helpMarker("Capsules around each bone of the skinned body, so cloth and hair don't go through it.");
        lCheckbox("Floor", &p.groundCollision);
        lCheckbox("Show colliders", &p.showColliders);
        lSliderFloat("Body collider size", &p.colliderScale, 0.5f, 1.5f, "%.2fx");
        {   // meshes by their real surface
            ImGui::Spacing();
            ImGui::TextUnformatted("Mesh colliders");
            ImGui::SameLine();
            helpMarker("Tick a mesh and cloth / hair collide with its real surface - the head, a visor, a hood -\ninstead of (or as well as) capsules. Animated meshes collide in their current pose.\nEach point stays on the side of the surface it started on, so hair under a visor stays under it.\nOnly the part near the cloth is used. Fast limbs are still best on capsules (thin cloth can be punched through in one frame).");
            if (ph.meshColliders.size() < app.scene.meshes.size()) ph.meshColliders.resize(app.scene.meshes.size(), 0);
            int shown = 0;
            for (int mi = 0; mi < (int)app.scene.meshes.size(); mi++) {
                const Mesh& me = app.scene.meshes[mi];
                if (me.deleted || me.stage) continue;
                if (mi < (int)ph.clothMeshes.size() && ph.clothMeshes[mi].enabled) continue;   // cloth itself
                ImGui::PushID(9000 + mi);
                bool on = ph.meshColliders[mi] != 0;
                if (ImGui::Checkbox(me.name.c_str(), &on)) ph.meshColliders[mi] = on ? 1 : 0;
                ImGui::PopID();
                shown++;
            }
            if (!shown) ImGui::TextDisabled("(no meshes)");
            else if (ph.meshColliderTriangles() > 0) ImGui::TextDisabled("%d triangles near the cloth", ph.meshColliderTriangles());
            ImGui::Spacing();
        }
        int remove = -1;
        for (int i = 0; i < (int)app.colliders.size(); i++) {
            App::Collider& c = app.colliders[i];
            ImGui::PushID(i);
            ImGui::Checkbox("##on", &c.enabled);
            ImGui::SameLine();
            if (ImGui::Selectable(c.name.c_str(), app.selKind == App::SelCollider && app.selIndex == i, ImGuiSelectableFlags_AllowOverlap,
                                  ImVec2(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - 6, 0))) {
                if (c.linkedMesh >= 0) { app.selKind = App::SelMesh; app.selIndex = c.linkedMesh; }
                else { app.selKind = App::SelCollider; app.selIndex = i; }
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("x")) remove = i;
            ImGui::PopID();
        }
        if (remove >= 0) {
            app.colliders.erase(app.colliders.begin() + remove);
            groupsItemRemoved(app, App::GroupColliders, remove);
            if (app.selKind == App::SelCollider) { app.selKind = App::SelNone; app.selIndex = -1; }
        }
        if (ImGui::Button("+ Sphere")) addCollider(app, 0);
        ImGui::SameLine();
        if (ImGui::Button("+ Capsule")) addCollider(app, 1);
        endSection();
    }
    physicsEditPanel(app);
    // ---- Wind and gravity
    if (beginSection("Wind & gravity", false)) {
        lSliderFloat("Wind", &p.windStrength, 0.0f, 20.0f, "%.1f");
        lSliderFloat("Direction", &p.windDirection, -180.0f, 180.0f, "%.0f deg");
        lSliderFloat("Gusts", &p.windTurbulence, 0.0f, 1.0f);
        lSliderFloat("Gravity", &p.gravity, 0.0f, 20.0f, "%.2f m/s2");
        endSection();
    }
    {
        const int first = frameOf(app, app.scene.timeBegin()), last = frameOf(app, app.scene.timeEnd());
        int n = 0;
        for (auto& kv : app.simCache.frames) n += kv.first >= first && kv.first <= last;
        ImGui::TextDisabled("Cached %d / %d frames (%.1f MB). Ctrl + drag cloth or hair to pull it.", n, std::max(1, last - first + 1), app.simCache.bytes / (1024.0f * 1024.0f));
    }
    ImGui::End();
}

static void aboutWindow(App& app) {
    if (!g_showAbout) return;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::Begin("About Stager", &g_showAbout, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
        float big = 128.0f * ImGui::GetStyle().FontScaleDpi;
        if (g_logo) ImGui::Image((ImTextureID)(intptr_t)g_logo, ImVec2(big, big));
        ImGui::SameLine();
        ImGui::BeginGroup();
        if (g_fontBold) ImGui::PushFont(g_fontBold, 0.0f);
        ImGui::Text("Stager %s", kVersion);
        if (g_fontBold) ImGui::PopFont();
        ImGui::TextDisabled("Character & animation showcase");
        ImGui::Spacing();
        ImGui::TextUnformatted("Made by Ben  -  eeb78120@gmail.com");
        ImGui::TextDisabled("GPU: %s", app.renderer.gpuName.c_str());
        ImGui::Spacing();
        if (ImGui::Button("Documentation"))
            ShellExecuteW(nullptr, L"open", L"https://claude.ai/artifact/D9wJnfjzxCi9a8eeCDcB5n", nullptr, nullptr, SW_SHOWNORMAL);
        ImGui::SameLine();
        if (ImGui::Button("Beginner's guide"))
            ShellExecuteW(nullptr, L"open", L"https://claude.ai/artifact/TmVdYWQjxCzcka9m1fcn9h", nullptr, nullptr, SW_SHOWNORMAL);
        ImGui::TextDisabled("Built with Dear ImGui, ImGuizmo, ufbx and stb. MP4 via Windows Media Foundation.");
        ImGui::EndGroup();
    }
    ImGui::End();
}

static void drawUI(App& app) {
    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("New stage", "Ctrl+N")) guardUnsaved(app, [&app] { newScene(app); });
            if (ImGui::MenuItem("Open...", "Ctrl+O")) guardUnsaved(app, [&app] { openSceneDialog(app); });
            if (ImGui::BeginMenu("Open recent", !g_recent.empty())) {
                std::string pick;
                for (const std::string& r : g_recent) if (ImGui::MenuItem(nameOf(r).c_str())) pick = r; else if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", r.c_str());
                ImGui::Separator();
                if (ImGui::MenuItem("Clear list")) { g_recent.clear(); saveSettingsFile(savedBackground(app.settings.bgPreset)); }
                ImGui::EndMenu();
                if (!pick.empty()) { if (fileExists(pick)) guardUnsaved(app, [&app, pick] { openAny(app, pick); }); else app.message = "That file isn't there any more:\n" + pick; }
            }
            if (ImGui::MenuItem("Scene setup...", nullptr, app.showSceneSetup)) app.showSceneSetup = !app.showSceneSetup;
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Say what each object is (character, prop, set, cloth, VFX), dress them with materials,\nand bring in the lights / cameras from a Maya or Blender scene (FBX).");
            if (ImGui::MenuItem("Save stage", "Ctrl+S")) saveScene(app);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("A .stage file holds the whole scene and every file it uses (character, animations, objects,\ntextures, HDRI) - send just that one file to anyone with Stager.");
            if (ImGui::MenuItem("Save stage as...", "Ctrl+Shift+S")) saveSceneAs(app);
            ImGui::Separator();
            if (ImGui::MenuItem("Import (FBX / OBJ)...", "Ctrl+I")) importDialog(app);
            if (ImGui::MenuItem("Import animation onto skeleton...")) importAnimationDialog(app);
            if (ImGui::MenuItem("Add object / prop (static mesh)...")) importPropDialog(app);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Adds the meshes of an FBX / OBJ as props: static objects (no skin, no animation)\nnext to your character - a chair, a sword, a set piece.");
            if (ImGui::MenuItem("Load HDRI sky...")) hdriDialog(app);
            ImGui::Separator();
            if (ImGui::MenuItem("Export web viewer (.html)...")) exportWebViewerDialog(app);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("One web page anyone can open in a browser: orbit the character, play and scrub the animation,\nturntable - like a Marmoset Viewer file, for your portfolio site or to send.");
            if (ImGui::MenuItem("Export animation (FBX)...", nullptr, false, !app.scene.joints.empty())) exportAnimationDialog(app);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("The skeleton with a key on every frame of the playing clip, as Stager plays it.\nImport it in Maya next to the original to compare.");
            if (ImGui::MenuItem("Reload", "Ctrl+R", false, !app.scene.path.empty())) loadFile(app, std::string(app.scene.path));
            if (ImGui::BeginMenu("Demo scenes")) {
                if (ImGui::MenuItem("Material spheres")) loadDemo(app, false);
                if (ImGui::MenuItem("Cloth on a ball")) loadDemo(app, true);
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::MenuItem(app.outputFormat == 1 ? "Render frames" : "Render MP4", nullptr, false, !app.job.active)) startExport(app, false);
            if (ImGui::MenuItem("Render still (PNG)")) startExport(app, true);
            if (ImGui::MenuItem("Render turnaround sheet")) renderTurnaround(app);
            ImGui::Separator();
            if (ImGui::MenuItem("Exit")) PostQuitMessage(0);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit")) {
            char u[64], r[64];
            snprintf(u, sizeof(u), "Undo  (%zu)", app.undoStack.size());
            snprintf(r, sizeof(r), "Redo  (%zu)", app.redoStack.size());
            if (ImGui::MenuItem(u, "Ctrl+Z", false, !app.undoStack.empty())) undo(app);
            if (ImGui::MenuItem(r, "Ctrl+Y", false, !app.redoStack.empty())) redo(app);
            ImGui::Separator();
            if (ImGui::MenuItem("Hide selected", "H", false, app.selKind == App::SelMesh)) app.scene.meshes[app.selIndex].visible = false;
            if (ImGui::MenuItem("Show everything", "Shift+H")) for (Mesh& m : app.scene.meshes) m.visible = true;
            if (ImGui::MenuItem("Delete selected", "Del")) deleteSelected(app);
            if (ImGui::MenuItem("Deselect", "Esc")) { app.selKind = App::SelNone; app.selIndex = -1; }
            ImGui::Separator();
            if (ImGui::MenuItem("Preferences...", "Ctrl+,")) app.showPrefs = true;
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Add")) { addMenuItems(app); ImGui::EndMenu(); }
        if (ImGui::BeginMenu("View")) {
            if (ImGui::BeginMenu("Panels")) {
                ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
                ImGui::MenuItem("Outliner", nullptr, &app.showScene);
                ImGui::MenuItem("Lights", nullptr, &app.showLook);
                ImGui::MenuItem("Visuals", nullptr, &app.showVisuals);
                ImGui::MenuItem("Materials", nullptr, &app.showMaterials);
                ImGui::MenuItem("Physics", nullptr, &app.showPhysics);
                ImGui::MenuItem("Render", nullptr, &app.showExport);
                ImGui::MenuItem("Timeline", nullptr, &app.showTimeline);
                ImGui::PopItemFlag();
                ImGui::EndMenu();
            }
            ImGui::Separator();
            ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
            ImGui::MenuItem("Helper grid", "G", &app.settings.grid);
            ImGui::MenuItem("Joints", "J", &app.settings.showJoints);
            ImGui::MenuItem("Joints X-ray", nullptr, &app.settings.jointsXRay);
            bool floor = app.settings.floorStyle == 1;
            if (ImGui::MenuItem("Floor", nullptr, &floor)) app.settings.floorStyle = floor ? 1 : 0;
            ImGui::MenuItem("Textures", nullptr, &app.settings.textures);
            bool wire = app.settings.wireframe > 0;
            if (ImGui::MenuItem("Wireframe", nullptr, &wire)) app.settings.wireframe = wire ? 1 : 0;
            ImGui::MenuItem("Show render frame", nullptr, &app.matchRenderAspect);
            ImGui::PopItemFlag();
            if (ImGui::BeginMenu("Background")) {
                const char* names[] = { "Dark", "Light grey", "Off-white", "Navy (reel)", "", "Studio (backdrop)" };
                for (int i : { 5, 0, 2, 3 })
                    if (ImGui::MenuItem(names[i], nullptr, app.settings.bgPreset == i)) setBackground(app.settings, i);
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Frame model", "F")) frameCamera(app);
            ImGui::Separator();
            ImGui::MenuItem("Get started card", nullptr, &app.showStartCard);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Window")) {
            ImGui::TextDisabled("Workspaces");
            for (int o = 0; o < kWorkspaceCount; o++) { const int i = kWorkspaceOrder[o]; if (ImGui::MenuItem(kWorkspaces[i], nullptr, g_workspace == i)) setWorkspace(app, i); }
            ImGui::Separator();
            ImGui::TextDisabled("Panels");
            ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
            ImGui::MenuItem("Outliner", nullptr, &app.showScene);
            ImGui::MenuItem("Lighting", nullptr, &app.showLook);
            ImGui::MenuItem("Visuals", nullptr, &app.showVisuals);
            ImGui::MenuItem("Materials", nullptr, &app.showMaterials);
            ImGui::MenuItem("Physics", nullptr, &app.showPhysics);
            ImGui::MenuItem("Render", nullptr, &app.showExport);
            ImGui::MenuItem("Timeline", nullptr, &app.showTimeline);
            ImGui::MenuItem("Sequencer", nullptr, &app.showSequencer);
            ImGui::MenuItem("Graph Editor", nullptr, &app.showGraph);
            ImGui::MenuItem("Modeling Toolkit", nullptr, &app.showModeling);
            ImGui::MenuItem("UV Editor", nullptr, &app.showUV);
            ImGui::MenuItem("Rigging Toolkit", nullptr, &app.showRigging);
            ImGui::PopItemFlag();
            ImGui::Separator();
            if (ImGui::MenuItem("Reset this layout")) setWorkspace(app, g_workspace);
            ImGui::TextDisabled("Drag a panel's tab out to float it; drop it on an edge to dock it.");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Help")) {
            if (ImGui::MenuItem("Beginner's guide"))
                ShellExecuteW(nullptr, L"open", L"https://claude.ai/artifact/TmVdYWQjxCzcka9m1fcn9h", nullptr, nullptr, SW_SHOWNORMAL);
            if (ImGui::MenuItem("Documentation"))
                ShellExecuteW(nullptr, L"open", L"https://claude.ai/artifact/D9wJnfjzxCi9a8eeCDcB5n", nullptr, nullptr, SW_SHOWNORMAL);
            if (ImGui::MenuItem("Save animation import report...", nullptr, false, !app.scene.lastRetargetReport.empty())) {
                std::string p = saveFileDialog(app.hwnd, L"Text file (*.txt)\0*.txt\0", L"txt", "stager_import_report.txt");
                if (!p.empty()) {
                    FILE* f = _wfopen(toWide(p).c_str(), L"wb");
                    if (f) { fwrite(app.scene.lastRetargetReport.data(), 1, app.scene.lastRetargetReport.size(), f); fclose(f); app.message = "Saved the report:\n" + p + "\n\nSend it (with the two FBX files if you can) to get the retarget fixed."; }
                }
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("How every joint of the last imported animation was matched - for troubleshooting.");
            if (ImGui::MenuItem("About Stager")) g_showAbout = true;
            ImGui::Separator();
            ImGui::TextUnformatted(
                "Viewport\n"
                "  Click ............ select object\n"
                "  Left drag ........ box select (Ctrl: add)\n"
                "  Alt+left / middle  orbit\n"
                "  Alt+middle / Shift+middle  pan\n"
                "  Right drag/wheel . zoom (also Alt+right)\n"
                "  Shift+left drag .. rotate key light\n"
                "  Ctrl+left drag ... pull cloth / hair\n"
                "  Axis widget ...... X / Y / Z: orthographic views\n"
                "  Numpad 5 ......... perspective / orthographic\n"
                "  4 / 5 / 6 ........ wireframe / shaded / textured\n"
                "  1 / 2 / 3 ........ smooth preview off / 1 / 2 levels\n"
                "  F ................ frame model\n"
                "  G / J ............ grid / joints\n"
                "  B ................ cycle background\n"
                "  Q / W / E / R .... select / move / rotate / scale\n"
                "  D (hold) ......... move the pivot\n"
                "  X / V (hold) ..... snap to grid / vertex\n"
                "  + / - ............ gizmo size\n"
                "  H / Shift+H ...... hide selected / show all\n"
                "  Esc / Del ........ deselect / delete\n"
                "  Shift+S .......... snapshot pose\n\n"
                "File\n"
                "  Ctrl+N / Ctrl+O .. new / open scene\n"
                "  Ctrl+I ........... import (add or replace)\n"
                "  Ctrl+S ........... save scene (Ctrl+Shift+S: save as)\n\n"
                "Edit\n"
                "  Ctrl+, ........... preferences\n"
                "  Ctrl+Z ........... undo\n"
                "  Ctrl+Y ........... redo (also Ctrl+Shift+Z)\n\n"
                "Timeline\n"
                "  Space ............ play / pause\n"
                "  Left / Right ..... step one frame\n"
                "  Home / End ....... first / last frame\n\n"
                "Sliders: double-click to type a value.\n"
                "Hover any setting's name for an explanation.");
            ImGui::EndMenu();
        }
        {   // workspace switcher, top right
            float w = ImGui::GetFontSize() * 8.5f;
            ImGui::SameLine(ImGui::GetWindowWidth() - w - ImGui::GetStyle().WindowPadding.x - 4);
            ImGui::SetNextItemWidth(w);
            if (ImGui::BeginCombo("##workspace", kWorkspaces[g_workspace])) {
                for (int o = 0; o < kWorkspaceCount; o++) { const int i = kWorkspaceOrder[o]; if (ImGui::Selectable(kWorkspaces[i], g_workspace == i)) setWorkspace(app, i); }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                ImGui::SetTooltip("Workspace: panel layouts for showcasing, modeling, animation, texturing, rendering, lighting and physics.\nAlso in the Window menu.");
        }
        ImGui::EndMainMenuBar();
    }
    mainToolbar(app);
    modelShelf(app);   // (Modeling / Texturing: Maya-style shelf under it)

    // Status bar along the bottom edge: scene info left, GPU + version right.
    ImGuiWindowFlags barFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar;
    if (ImGui::BeginViewportSideBar("##status", ImGui::GetMainViewport(), ImGuiDir_Down, ImGui::GetFrameHeight(), barFlags)) {
        if (ImGui::BeginMenuBar()) {
            ImGuiIO& sio = ImGui::GetIO();
            {   // frame rate: green / yellow / red
                float fps = sio.Framerate;
                ImVec4 col = fps >= 50 ? ImVec4(0.45f, 0.85f, 0.5f, 1) : fps >= 25 ? ImVec4(0.95f, 0.8f, 0.3f, 1) : ImVec4(1.0f, 0.4f, 0.35f, 1);
                ImGui::TextColored(col, "%.0f FPS", fps);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%.1f ms per frame. The viewport is capped at your monitor's refresh rate.", 1000.0f / std::max(fps, 1.0f));
            }
            if (app.physics.settings.enabled && app.physics.active()) {
                ImGui::SameLine(0, 14);
                bool slow = app.physicsMs > 20.0f;
                char buf[64];
                snprintf(buf, sizeof(buf), "Physics %.1f ms%s##phys", app.physicsMs, slow ? " (slow)" : "");
                ImGui::PushStyleColor(ImGuiCol_Text, slow ? ImVec4(1.0f, 0.45f, 0.35f, 1) : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                if (ImGui::Selectable(buf, false, 0, ImVec2(ImGui::CalcTextSize(buf, nullptr, true).x, 0))) { app.physics.settings.enabled = false; app.message = "Physics paused - turn it back on in the Physics panel or click Physics in the footer."; }
                ImGui::PopStyleColor();
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Time the cloth / hair simulation takes each frame. Click to pause physics.\n"
                                      "If it's slow: lower Cloth > Resolution in Physics, or Bake the simulation once.");
            } else if (!app.physics.settings.enabled && (app.physics.clothCount() > 0 || app.physics.springJointCount() > 0)) {
                ImGui::SameLine(0, 14);
                if (ImGui::Selectable("Physics off##phys", false, 0, ImVec2(ImGui::CalcTextSize("Physics off").x, 0))) { app.physics.settings.enabled = true; app.timeJumped = true; }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click to turn physics back on.");
            }
            {
                size_t tris = 0, verts = sceneVertexCount(app);
                for (const Mesh& m : app.scene.meshes) if (!m.deleted) tris += m.indices.size() / 3;
                ImGui::SameLine(0, 18);
                ImGui::TextDisabled("%s tris  |  %s verts  |  %s joints  |  %s meshes", withCommas(tris).c_str(), withCommas(verts).c_str(),
                                    withCommas(app.scene.joints.size()).c_str(), withCommas(app.scene.meshes.size()).c_str());
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Vertices count each point once (UV seams and hard edges don't add extra).");
            }
            ImGui::SameLine(0, 18);
            ImGui::TextDisabled("%s", app.activeCamera >= 0 ? app.scene.cameras[app.activeCamera].name.c_str() : "Orbit camera");
            if (app.selKind != App::SelNone) { ImGui::SameLine(0, 18); ImGui::TextDisabled("Selected: %s", selectionName(app)); }
            char right[300];
            snprintf(right, sizeof(right), "GPU: %s     Stager %s", app.renderer.gpuName.c_str(), kVersion);
            float w = ImGui::CalcTextSize(right).x;
            float x = ImGui::GetWindowWidth() - w - ImGui::GetStyle().WindowPadding.x - 6;
            if (x > ImGui::GetCursorPosX() + 18) { ImGui::SameLine(x); ImGui::TextDisabled("%s", right); }
            ImGui::EndMenuBar();
        }
    }
    ImGui::End();

    ImGuiID dock = ImGui::GetID("MainDockSpace");
    if (app.resetLayout || !ImGui::DockBuilderGetNode(dock)) { buildDefaultLayout(dock); app.resetLayout = false; }
    ImGui::DockSpaceOverViewport(dock, ImGui::GetMainViewport());

    viewportWindow(app);
    outlinerWindow(app);
    visualsWindow(app);
    lightsWindow(app);
    materialsWindow(app);
    physicsWindow(app);
    sequencerWindow(app);
    graphEditorWindow(app);
    modelingWindow(app);
    uvEditorWindow(app);
    sceneSetupWindow(app);
    riggingWindow(app);
    renderWindow(app);
    timelineWindow(app);
    aboutWindow(app);
    prefsWindow(app);
    importAskPopup(app);
    rayTracingPopup(app);
    eyedropperUpdate();
    if (app.settings.rayTraced && !app.renderer.rtError().empty() && app.message.empty()) {
        app.message = app.renderer.rtError();
        app.settings.rayTraced = false;
    }

    // Keyboard shortcuts (not while typing in a text field)
    ImGuiIO& io = ImGui::GetIO();
    const double keyTimeBefore = app.time;
    if (!io.WantTextInput && !g_eye.active) {
        const double ft = 1.0 / app.scene.fps;
        const bool modelKeys = modelingKeys(app) || rigKeys(app) || modelingActive() || g_rig.sel >= 0;   // F8-F11, B, Ctrl+E, Del... in component modes
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, true)) { if (io.KeyShift) redo(app); else undo(app); }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, true)) redo(app);
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_G, false) && app.multi.size() > 1) newGroup(app, app.multiKind, app.multi);
        if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) app.playing = !app.playing;
        if (!g_graphHovered && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) frameSelected(app);   // Maya: F frames the selection
        if (!g_graphHovered && !io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_A, false)) frameCamera(app);   // A frames everything
        if (ImGui::IsKeyPressed(ImGuiKey_Keypad5, false)) { app.orthoView = !app.orthoView; app.orthoAxis = -1; }
        if (!io.KeyCtrl && !io.KeyShift && !io.KeyAlt) {   // Maya: 4 / 5 / 6 shading, 1 / 2 / 3 smooth preview
            if (ImGui::IsKeyPressed(ImGuiKey_4, false)) setShadingMode(app.settings, 0);
            if (ImGui::IsKeyPressed(ImGuiKey_5, false)) setShadingMode(app.settings, 1);
            if (ImGui::IsKeyPressed(ImGuiKey_6, false)) setShadingMode(app.settings, 2);
            if (ImGui::IsKeyPressed(ImGuiKey_1, false)) setSmoothPreview(app, 0);
            if (ImGui::IsKeyPressed(ImGuiKey_2, false)) setSmoothPreview(app, 1);
            if (ImGui::IsKeyPressed(ImGuiKey_3, false)) setSmoothPreview(app, 2);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_G, false) && !io.KeyCtrl) app.settings.grid = !app.settings.grid;
        if (ImGui::IsKeyPressed(ImGuiKey_J, false)) app.settings.showJoints = !app.settings.showJoints;
        if (!modelKeys && ImGui::IsKeyPressed(ImGuiKey_B, false)) { int b = app.settings.bgPreset; setBackground(app.settings, b == 5 ? 0 : b == 0 ? 2 : b == 2 ? 3 : 5); }
        if (io.KeyShift && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) takeSnapshot(app);
        // keys (Maya): S keys the selection (nothing selected: the camera), Shift+W / E / R only move / turn / scale
        if (!io.KeyShift && !io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_S, false)) keyObject(app, selChanObject(app), -1);
        if (io.KeyShift && !io.KeyCtrl) {
            if (ImGui::IsKeyPressed(ImGuiKey_W, false)) keyObject(app, selChanObject(app), 0);
            if (ImGui::IsKeyPressed(ImGuiKey_E, false)) keyObject(app, selChanObject(app), 1);
            if (ImGui::IsKeyPressed(ImGuiKey_R, false)) keyObject(app, selChanObject(app), 2);
        }
        // Ctrl+C / Ctrl+V outside the Graph Editor: the selection's keys on this frame (copy a pose to another frame / object)
        if (io.KeyCtrl && !g_graphFocused && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_C, false)) {
            int n = copyKeys(app, false, selChanObject(app), keyFrameTime(app, app.time), false);
            showToast(app, n ? (std::to_string(n) + " keys copied from this frame") : std::string("No keys on this frame to copy"));
        }
        if (io.KeyCtrl && !g_graphFocused && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
            int n = pasteKeys(app, keyFrameTime(app, app.time), selChanObject(app));
            showToast(app, n ? (std::to_string(n) + " keys pasted") : std::string("Nothing copied"));
        }
        if (!io.KeyCtrl && !(modelKeys && io.KeyShift) && (ImGui::IsKeyPressed(ImGuiKey_Period, false) || ImGui::IsKeyPressed(ImGuiKey_Comma, false))) {   // next / previous key
            const bool next = ImGui::IsKeyPressed(ImGuiKey_Period, false);
            const std::string obj = selChanObject(app);
            double best = next ? 1e30 : -1e30;
            const bool own = objectHasKeys(app, obj);   // the selection's keys, or any if it has none
            for (auto& kv : app.curves) {
                if (own && kv.first.compare(0, obj.size() + 1, obj + ".") != 0) continue;
                for (const Key& k : kv.second.keys) {
                    if (next && k.t > app.time + 1e-6 && k.t < best) best = k.t;
                    if (!next && k.t < app.time - 1e-6 && k.t > best) best = k.t;
                }
            }
            if (std::fabs(best) < 1e29) { app.time = best; app.playing = false; }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_H, false) && !io.KeyCtrl) {
            if (io.KeyShift) { for (Mesh& m : app.scene.meshes) if (!m.deleted) m.visible = true; }
            else if (app.selKind == App::SelMesh) app.scene.meshes[app.selIndex].visible = false;
        }
        if (!io.KeyCtrl && !io.KeyShift) {
            if (ImGui::IsKeyPressed(ImGuiKey_Q, false)) app.gizmoOp = 3;
            if (ImGui::IsKeyPressed(ImGuiKey_W, false)) app.gizmoOp = 0;
            if (ImGui::IsKeyPressed(ImGuiKey_E, false)) app.gizmoOp = 1;
            if (ImGui::IsKeyPressed(ImGuiKey_R, false)) app.gizmoOp = 2;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Equal, true) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd, true)) app.gizmoSize = std::min(0.35f, app.gizmoSize * 1.15f);
        if (ImGui::IsKeyPressed(ImGuiKey_Minus, true) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract, true)) app.gizmoSize = std::max(0.04f, app.gizmoSize / 1.15f);
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && !g_graphFocused && !modelKeys) deleteSelected(app);
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Comma, false)) app.showPrefs = true;
        if (!modelKeys && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { app.selKind = App::SelNone; app.selIndex = -1; }
        if (app.time != keyTimeBefore) app.timeJumped = true;
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) { app.playing = false; app.time = std::min(playEndFrame(app) * ft, (std::lround(app.time / ft) + 1) * ft); }
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) { app.playing = false; app.time = std::max(playStartFrame(app) * ft, (std::lround(app.time / ft) - 1) * ft); }
        if (ImGui::IsKeyPressed(ImGuiKey_Home, false)) app.time = playStartFrame(app) * ft;
        if (ImGui::IsKeyPressed(ImGuiKey_End, false)) app.time = playEndFrame(app) * ft;
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) guardUnsaved(app, [&app] { openSceneDialog(app); });
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_I, false)) importDialog(app);
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_N, false)) guardUnsaved(app, [&app] { newScene(app); });
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) { if (io.KeyShift) saveSceneAs(app); else saveScene(app); }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_R, false) && !app.scene.path.empty()) loadFile(app, std::string(app.scene.path));
    }

    overwritePrompt(app);
    unsavedPrompt(app);
    if (!app.message.empty() && !ImGui::IsPopupOpen("Message")) ImGui::OpenPopup("Message");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(300, 0), ImVec2(900, 700));
    if (ImGui::BeginPopupModal("Message", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 40);
        ImGui::TextUnformatted(app.message.c_str());
        ImGui::PopTextWrapPos();
        if (ImGui::Button("OK", ImVec2(120, 0))) { app.message.clear(); ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
}

// ============================================================================
// Window procedure
// ============================================================================
static LRESULT WINAPI WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    g_gotInput = true;
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) return true;
    switch (msg) {
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED) return 0;
        g_resizeW = (UINT)LOWORD(lParam);
        g_resizeH = (UINT)HIWORD(lParam);
        return 0;
    case WM_DROPFILES: {
        HDROP drop = (HDROP)wParam;
        wchar_t file[MAX_PATH];
        if (DragQueryFileW(drop, 0, file, MAX_PATH)) g_pendingLoad = toUtf8(file);
        DragFinish(drop);
        return 0;
    }
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_KEYMENU) return 0; // no Alt menu
        break;
    case WM_CLOSE:   // unsaved changes: ask first (Save / Don't save / Cancel)
        if (g_app && docDirty(*g_app)) { guardUnsaved(*g_app, [] { DestroyWindow(g_app->hwnd); }); return 0; }
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ============================================================================
// Entry point
// ============================================================================
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    ImGui_ImplWin32_EnableDpiAwareness();
    float dpi = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY));

    HICON icon = LoadIconW(hInstance, MAKEINTRESOURCEW(101));   // assets/stage.ico, embedded by app.rc
    HICON iconSmall = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    WNDCLASSEXW wc = { sizeof(wc), CS_CLASSDC, WndProc, 0, 0, hInstance, icon ? icon : LoadIconW(nullptr, IDI_APPLICATION),
                       LoadCursorW(nullptr, IDC_ARROW), nullptr, nullptr, L"Stager", iconSmall };
    RegisterClassExW(&wc);
    loadSettingsFile();
    std::wstring title = L"Stager " + toWide(kVersion);
    HWND hwnd = CreateWindowW(wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW, 80, 60,
                              (int)(1500 * dpi), (int)(900 * dpi), nullptr, nullptr, hInstance, nullptr);
    if (!createDevice(hwnd)) {
        MessageBoxW(hwnd, L"Could not create a Direct3D 11 device.\nPlease update your graphics driver.", L"Stager", MB_ICONERROR);
        return 1;
    }
    DragAcceptFiles(hwnd, TRUE);
    ShowWindow(hwnd, SW_SHOWMAXIMIZED);
    UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    GImDockMinSizeHook = dockMinSize;
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable; // (keyboard nav off so Space/arrows drive the timeline)
#ifdef NDEBUG
    io.ConfigDebugHighlightIdConflicts = false;   // developer warning; never pop it up in release builds
#endif
    static std::string iniPath = exeDirectory() + "stager_layout_20.ini";   // 0.20: right panels in two stacks; timeline above the Graph Editor
    io.IniFilename = iniPath.c_str();
    applyTheme(dpi);
    // Segoe UI (the Windows 10/11 system font) + Segoe icon font for the small menu icons,
    // and Segoe UI Semibold for section headers.
    {
        wchar_t winDir[MAX_PATH];
        GetWindowsDirectoryW(winDir, MAX_PATH);
        auto fontPath = [&](const wchar_t* name) {
            std::wstring p = std::wstring(winDir) + L"\\Fonts\\" + name;
            return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES ? toUtf8(p) : std::string();
        };
        std::string regular = fontPath(L"segoeui.ttf"), bold = fontPath(L"seguisb.ttf");
        std::string icons = fontPath(L"SegoeIcons.ttf");          // Windows 11: Segoe Fluent Icons
        if (icons.empty()) icons = fontPath(L"segmdl2.ttf");       // Windows 10: Segoe MDL2 Assets
        static const ImWchar iconRange[] = { 0xE700, 0xF8FF, 0 };
        auto addIcons = [&]() {
            if (icons.empty()) return;
            ImFontConfig cfg;
            cfg.MergeMode = true;
            cfg.GlyphOffset = ImVec2(0, 2.0f);
            io.Fonts->AddFontFromFileTTF(icons.c_str(), 15.0f, &cfg, iconRange);
        };
        if (!regular.empty()) { io.Fonts->AddFontFromFileTTF(regular.c_str(), 17.0f); addIcons(); g_icons = !icons.empty(); }
        if (!bold.empty()) { g_fontBold = io.Fonts->AddFontFromFileTTF(bold.c_str(), 17.0f); addIcons(); }
        ImGui::GetStyle().FontSizeBase = 17.0f;
    }
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_device, g_context);

    static App app;
    g_app = &app;
    app.hwnd = hwnd;
    std::string err;
    if (!app.renderer.init(g_device, g_context, err)) {
        MessageBoxW(hwnd, toWide(err).c_str(), L"Stager", MB_ICONERROR);
        return 1;
    }
    {
        int lw = 0, lh = 0, ln = 0;
        unsigned char* px = stbi_load_from_memory(kLogoPng, (int)sizeof(kLogoPng), &lw, &lh, &ln, 4);
        if (px) { g_logo = app.renderer.createTexture(px, lw, lh); stbi_image_free(px); }
        px = stbi_load_from_memory(kIconsPng, (int)sizeof(kIconsPng), &lw, &lh, &ln, 4);
        if (px) { g_iconTex = app.renderer.createTexture(px, lw, lh); stbi_image_free(px); }
    }
    setBackground(app.settings, savedBackground(g_bgPresetSaved));
    applyPrefs(app);
    registerStageFiles(false);            // .stage files: Stager's icon, double-click opens them
    stbi_write_png_compression_level = 2; // faster PNG writing for frame sequences

    // Open a file passed on the command line (e.g. "Open with" or dropped on the .exe).
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc > 1) {   // a .stage / .stager / .fbx / .obj passed in (double-click, "Open with")
        app.scene.makeDefault(); sceneLoaded(app); app.playing = false;
        openAny(app, toUtf8(argv[1]));
        app.showStartCard = false;
    } else {   // the sample character in clay (bin\samples\Jigsaw.fbx), or the demo spheres if it's missing
        const std::string sample = exeDirectory() + "samples\\Jigsaw.fbx";
        std::error_code ec;
        if (std::filesystem::exists(std::filesystem::u8path(sample), ec)) {
            loadFile(app, sample);
            app.settings.clay = true;
            app.settings.clayRoughness = 0.45f;
            app.showStartCard = false;
        } else { app.scene.makeDefault(); sceneLoaded(app); }
        app.playing = false;
    }
    if (argv) LocalFree(argv);

    auto last = std::chrono::steady_clock::now();
    int idleFrames = 0;
    bool done = false;
    while (!done) {
        // Power saver: when nothing moves, sleep until input arrives.
        bool busy = app.playing || g_rl.on || app.turntable || app.job.active || !g_pendingLoad.empty() || app.camAnim ||
                    app.grabbing || eyedropperActive() || ImGui::GetTime() < app.toastUntil ||
                    (app.settings.rayTraced && app.settings.mode == 0 && app.renderer.rtSampleCount() < app.settings.rtMaxSamples && app.renderer.rtError().empty()) ||
                    (app.physics.active() && app.physics.settings.simulateWhilePaused);
        if (app.powerSaver && !busy && idleFrames > 4)
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 500, QS_ALLINPUT);

        g_gotInput = false;
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done) break;
        idleFrames = g_gotInput ? 0 : idleFrames + 1;

        if (g_occluded && g_swapChain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED) { Sleep(30); continue; }
        g_occluded = false;
        if (g_resizeW != 0 && g_resizeH != 0) {
            if (g_backBufferRTV) { g_backBufferRTV->Release(); g_backBufferRTV = nullptr; }
            g_swapChain->ResizeBuffers(0, g_resizeW, g_resizeH, DXGI_FORMAT_UNKNOWN, g_swapFlags);
            g_resizeW = g_resizeH = 0;
            createBackBufferRTV();
        }
        if (!g_pendingLoad.empty()) {
            std::string p = g_pendingLoad; g_pendingLoad.clear();
            std::string low = p; for (char& c : low) c = (char)std::tolower((unsigned char)c);
            if ((low.size() > 7 && low.substr(low.size() - 7) == ".stager") || (low.size() > 6 && low.substr(low.size() - 6) == ".stage")) guardUnsaved(app, [&app, p] { openAny(app, p); }); else importFile(app, p);
        }

        auto now = std::chrono::steady_clock::now();
        double dt = std::min(0.1, std::chrono::duration<double>(now - last).count());
        last = now;

        // Advance time
        if (app.playing && !app.job.active) {
            app.time += dt * app.speed;
            double t0 = playStartFrame(app) / app.scene.fps, t1 = playEndFrame(app) / app.scene.fps;   // the playback range
            if (app.time < t0) app.time = t0;
            if (app.time > t1) {
                if (app.loop && t1 > t0) app.time = t0 + std::fmod(app.time - t0, t1 - t0 + 1.0 / app.scene.fps);
                else { app.time = t1; app.playing = false; }
            }
        }
        if (app.turntable && !app.job.active) app.turntableAngle = std::fmod(app.turntableAngle + (float)(dt * app.turntableSpeed), 360.0f);

        ImGui::GetStyle().FontScaleMain = app.uiScale;
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        ImGuizmo::BeginFrame();
        drawUI(app);
        {   // window title: the open stage (or file)
            static std::string lastTitle;
            std::string t = "Stager " + std::string(kVersion) + "  -  " + (app.scenePath.empty() ? (app.scene.displayName.empty() ? std::string("Untitled") : app.scene.displayName) : nameOf(app.scenePath));
            if (t != lastTitle) { SetWindowTextW(app.hwnd, toWide(t).c_str()); lastTitle = t; }
        }
        syncStudio(app);
        if (app.cleanPending) markClean(app);   // the state just loaded / saved is "no changes" (after the studio set is in)
        {   // undo snapshots only after input (state can't change otherwise) - saves work every frame
            static int undoFrames = 8;
            if (g_gotInput) undoFrames = 8;
            if (undoFrames > 0) { undoFrames--; undoTrack(app); }
        }
        ImGui::Render();

        // Colliders you added (and the demo ball) push cloth and hair around live.
        {
            std::vector<Capsule> ext;
            for (const App::Collider& c : app.colliders) if (c.enabled) ext.push_back(colliderWorld(app, c));
            app.physics.setExternalColliders(ext);
        }
        // Export frames first (they drive the pose + physics while exporting), then the live viewport.
        stepExport(app);
        syncSubdivision(app);
        const bool rayTraced = app.settings.rayTraced && app.settings.mode == 0;
        if (!app.job.active) {
            // Whole frames, like Maya: the scene rate is what you see (12 fps looks like 12 fps)
            const double fpsNow = std::max(1.0, app.scene.fps);
            const double tShow = app.smoothPlayback ? app.time : std::floor(app.time * fpsNow + 1e-4) / fpsNow;
            computePose(app, tShow, app.turntableAngle);
            // Ray traced: hold physics still while paused so the image can settle (pulling cloth still works)
            bool idleSim = app.physics.settings.simulateWhilePaused && (!rayTraced || app.grabbing);
            double simDt = app.playing ? dt * app.speed : (idleSim ? dt : 0.0);
            if (app.bake.active) {
                stepBake(app);   // leaves the pose + cloth at the frame just baked
                if (!app.bake.active) { computePose(app, app.time, app.turntableAngle); simulateLive(app, 0.0, true); }
            }
            else simulateLive(app, simDt, app.timeJumped);
            app.timeJumped = false;
            updateBounds(app);
        }
        CameraView cam = buildCamera(app, (float)app.viewportW / app.viewportH);
        RenderExtras extras;
        std::vector<Vec3> colliderLines;
        // (colliders draw as see-through capsules in the viewport overlay now, not lines)
        lightLines(app, colliderLines);
        if (!colliderLines.empty()) extras.lines = &colliderLines;
        extras.rtSamples = app.renderer.rtSampleCount() < app.settings.rtMaxSamples ? 1 : 0;
        if (app.selKind == App::SelCharacter) { extras.selectedInstance = 0; extras.selectedMesh = -1; }
        else if (app.selKind == App::SelMesh) { extras.selectedInstance = 0; extras.selectedMesh = app.selIndex; }
        else if (app.selKind == App::SelSnapshot) { extras.selectedInstance = 1 + app.selIndex; extras.selectedMesh = -1; }
        std::vector<DrawInstance> instances = buildInstances(app);
        RenderSettings drawSettings = lightsForModel(app, app.settings, app.poseAngle);
        addGlowLights(app, drawSettings);
        app.renderer.render(app.viewportRT, app.scene, instances, drawSettings, cam, app.stageMin, app.stageMax, extras);

        const float clear[4] = { 0.08f, 0.08f, 0.09f, 1.0f };
        g_context->OMSetRenderTargets(1, &g_backBufferRTV, nullptr);
        g_context->ClearRenderTargetView(g_backBufferRTV, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        // Frame rate: vsync (smooth, cool) or unlimited (Preferences > Performance)
        HRESULT hr = app.frameLimit == 1 ? g_swapChain->Present(0, g_tearing ? DXGI_PRESENT_ALLOW_TEARING : 0) : g_swapChain->Present(1, 0);
        g_occluded = (hr == DXGI_STATUS_OCCLUDED);
    }

    saveSettingsFile(savedBackground(app.settings.bgPreset));
    finishVideo(app);
    app.viewportRT.release();
    app.exportRT.release();
    if (g_logo) { g_logo->Release(); g_logo = nullptr; }
    if (g_iconTex) { g_iconTex->Release(); g_iconTex = nullptr; }
    for (RenderTarget& t : app.thumbs) t.release();
    app.renderer.shutdown();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    destroyDevice();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return 0;
}
