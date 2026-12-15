// Entry point: window, message loop and frame pacing.
#include "StagerApp.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

// Ask laptop drivers (NVIDIA Optimus / AMD switchable graphics) for the fast GPU.
extern "C" {
__declspec(dllexport) DWORD NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}

// Window procedure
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
        if ((wParam & 0xfff0) == SC_KEYMENU) return 0;
        break;
    case WM_CLOSE:
        if (g_app && docDirty(*g_app)) { guardUnsaved(*g_app, [] { DestroyWindow(g_app->hwnd); }); return 0; }
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// Entry point
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    ImGui_ImplWin32_EnableDpiAwareness();
    float dpi = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY));

    HICON icon = LoadIconW(hInstance, MAKEINTRESOURCEW(101));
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
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
#ifdef NDEBUG
    io.ConfigDebugHighlightIdConflicts = false;
#endif
    static std::string iniPath = userDataDirectory() + "stager_layout_20.ini";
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
        std::string icons = fontPath(L"SegoeIcons.ttf");
        if (icons.empty()) icons = fontPath(L"segmdl2.ttf");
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
        {
            std::string_view ttf = loadResource(IDR_FONT_TITLE);
            if (!ttf.empty()) {
                ImFontConfig cfg;
                cfg.FontDataOwnedByAtlas = false;   // the bytes live in the exe
                g_fontTitle = io.Fonts->AddFontFromMemoryTTF((void*)ttf.data(), (int)ttf.size(), 48.0f, &cfg);
            }
        }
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
    // get the ray tracer's shader ready in the background now, so switching to Ray traced later is instant
    // (it only really compiles after an update - otherwise it loads from the shader cache in a moment)
    app.renderer.startRtCompile();
    auto textureFromResource = [&](int id) -> ID3D11ShaderResourceView* {
        std::string_view png = loadResource(id);
        int w = 0, h = 0, n = 0;
        unsigned char* px = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(png.data()), (int)png.size(), &w, &h, &n, 4);
        if (!px) return nullptr;
        ID3D11ShaderResourceView* srv = app.renderer.createTexture(px, w, h);
        stbi_image_free(px);
        return srv;
    };
    g_logo = textureFromResource(IDR_LOGO_PNG);
    g_iconTex = textureFromResource(IDR_ICONS_PNG);
    setBackground(app.settings, savedBackground(g_bgPresetSaved));
    applyPrefs(app);
    // the workspace's panels; a layout saved by an older version is rebuilt (panels moved in 1.1)
    if (g_layoutVersion < kLayoutVersion) setWorkspace(app, g_workspace); else setWorkspacePanels(app, g_workspace);
    registerStageFiles(false);
    stbi_write_png_compression_level = 2;

    // Open a file passed on the command line (e.g. "Open with" or dropped on the .exe).
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc > 1) {
        app.scene.makeDefault(); sceneLoaded(app); app.playing = false;
        openAny(app, toUtf8(argv[1]));
        app.showStartCard = false;
        g_showSplash = false;
    } else {
        // an open stage with a sphere on the grid, ready to look at (File > New from preset has the sample
        // character, an animation stage, a still life)
        newScene(app);
        app.settings.grid = true;
        addBuiltin(app, "sphere");
        selectItem(app, App::SelNone, -1);
        frameCamera(app);
        app.cleanPending = true;   // nothing to save yet
        app.playing = false;
    }
    if (argv) LocalFree(argv);

    auto last = std::chrono::steady_clock::now();
    int idleFrames = 0;
    bool done = false;
    appLogInit(app);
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
            if ((low.size() > 7 && low.substr(low.size() - 7) == ".stager") || (low.size() > 6 && low.substr(low.size() - 6) == ".stage")) guardUnsaved(app, [p] { openAny(*g_app, p); }); else importFile(app, p);
        }

        auto now = std::chrono::steady_clock::now();
        double dt = std::min(0.1, std::chrono::duration<double>(now - last).count());
        last = now;

        // Advance time
        if (app.playing && !app.job.active) {
            app.time += dt * app.speed;
            double t0 = playStartFrame(app) / app.scene.fps, t1 = playEndFrame(app) / app.scene.fps;
            if (app.time < t0) app.time = t0;
            if (app.time > t1) {
                if (app.loop && t1 > t0) app.time = t0 + std::fmod(app.time - t0, t1 - t0 + 1.0 / app.scene.fps);
                else { app.time = t1; app.playing = false; }
            }
        }
        if (app.turntable && !app.job.active) app.turntableAngle = std::fmod(app.turntableAngle + (float)(dt * app.turntableSpeed), 360.0f);

        ImGui::GetStyle().FontScaleMain = app.uiScale * (g_compact ? 0.88f : 1.0f);
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        ImGuizmo::BeginFrame();
        ImGuizmo::AllowAxisFlip(false);   // the arrows keep pointing along +X / +Y / +Z wherever the camera is (Maya)
        drawUI(app);
        appLogFrame(app);
        if (g_focusTab && --g_focusTabFrames <= 0) g_focusTab = nullptr;
        {
            static std::string lastTitle;
            std::string t = "Stager " + std::string(kVersion) + "  -  " + (app.scenePath.empty() ? (app.scene.displayName.empty() ? std::string("Untitled") : app.scene.displayName) : nameOf(app.scenePath));
            if (t != lastTitle) { SetWindowTextW(app.hwnd, toWide(t).c_str()); lastTitle = t; }
        }
        syncStudio(app);
        if (app.cleanPending) markClean(app);
        {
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
                stepBake(app);
                if (!app.bake.active) { computePose(app, app.time, app.turntableAngle); simulateLive(app, 0.0, true); }
            }
            else simulateLive(app, simDt, app.timeJumped);
            app.timeJumped = false;
            updateBounds(app);
        }
        CameraView cam = buildCamera(app, (float)app.viewportW / app.viewportH);
        RenderExtras extras;
        std::vector<Vec3> colliderLines;
        if (app.showIcons) lightLines(app, colliderLines);
        if (!colliderLines.empty()) extras.lines = &colliderLines;
        if (!g_ctrlTris.empty()) extras.overlay = &g_ctrlTris;
        if (!g_ctrlTrisTop.empty()) extras.overlayTop = &g_ctrlTrisTop;
        extras.rtSamples = app.renderer.rtSampleCount() < app.settings.rtMaxSamples ? 1 : 0;
        app.renderer.rtDenoiseTarget = app.settings.rtMaxSamples;
        if (app.selKind == App::SelCharacter) { extras.selectedInstance = 0; extras.selectedMesh = -1; }
        else if (app.selKind == App::SelMesh) { extras.selectedInstance = 0; extras.selectedMesh = app.selIndex; }
        else if (app.selKind == App::SelSnapshot) { extras.selectedInstance = 1 + app.selIndex; extras.selectedMesh = -1; }
        std::vector<DrawInstance> instances = buildInstances(app);
        RenderSettings drawSettings = lightsForModel(app, app.settings, app.poseAngle);
        // a ray-traced render is using the ray tracer: the viewport shows real time until it's done
        if (app.job.active && drawSettings.rayTraced) drawSettings.rayTraced = false;
        addGlowLights(app, drawSettings);
        app.renderer.render(app.viewportRT, app.scene, instances, drawSettings, cam, app.stageMin, app.stageMax, extras);
        g_ctrlTris.clear(); g_ctrlTrisTop.clear();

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
