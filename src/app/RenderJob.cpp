// Frame export: playblast / high-quality frames to PNG and MP4.
#include "StagerApp.h"

static void beginExport(App& app, bool singleFrame, const std::string& folder, const std::string& base);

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

double videoMbps(int w, int h, double fps, int quality) { return VideoWriter::bitrateFor(w & ~1, h & ~1, fps, quality) / 1e6; }

void startExport(App& app, bool singleFrame) {
    std::string folder = app.exportFolder[0] ? app.exportFolder : defaultRenderFolder();
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(folder), ec);
    if (ec) { app.message = "Could not create output folder:\n" + folder; return; }
    if (app.job.active) return;
    std::string base = exportBaseName(app, singleFrame);
    if (app.exportAsk) {
        const bool mp4 = !singleFrame && app.outputFormat != 1;
        std::string p = mp4 ? saveFileDialog(app.hwnd, L"MP4 video (*.mp4)\0*.mp4\0", L"mp4", folder + "\\" + base + ".mp4")
                            : saveFileDialog(app.hwnd, L"PNG image (*.png)\0*.png\0", L"png", folder + "\\" + base + ".png");
        if (p.empty()) return;
        std::filesystem::path fp = std::filesystem::u8path(p);
        std::string f = fp.parent_path().u8string(), b = fp.stem().u8string();
        if (!singleFrame && !mp4) { std::string cl = exportClash(app, singleFrame, f, b); if (!cl.empty()) { g_pendingExport.ask = true; g_pendingExport.single = singleFrame; g_pendingExport.base = b; g_pendingExport.folder = f; g_pendingExport.existing = cl; return; } }
        beginExport(app, singleFrame, f, b);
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

void overwritePrompt(App& app) {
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
        if (ImGui::Button("Keep both", ImVec2(w, 0))) {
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

// The camera a render looks through, chosen when it starts: Render camera (Render panel), or - for "Current
// view" - whatever the viewport looks through right then. Switching cameras / orbiting during the render
// changes the viewport only.
static void lockRenderCamera(App& app) {
    ExportJob& j = app.job;
    j.camUser = j.camFile = -1; j.camCuts = false;
    j.camOrbit = app.orbit; j.camOrtho = app.orthoView;
    j.stillTime = app.time;
    const int rc = app.renderCam;
    if (rc >= 1000 && rc - 1000 < (int)app.scene.cameras.size()) j.camFile = rc - 1000;
    else if (rc >= 0 && rc < (int)app.userCameras.size()) j.camUser = rc;
    else {
        j.camCuts = app.useCuts && !app.cuts.empty();
        if (app.activeCamera >= 0) j.camFile = app.activeCamera;
        else if (app.viewCam >= 0) j.camUser = app.viewCam;
    }
    if (j.camUser >= 0 || j.camFile >= 0) j.camOrtho = false;
    j.camOrbitKeyed = false;
    for (const auto& kv : app.curves) if (kv.first.rfind("cam.", 0) == 0 && !kv.second.keys.empty()) { j.camOrbitKeyed = true; break; }
}

// That camera at time t (its keys and the cuts applied), without touching the viewport's own camera
static CameraView jobCamera(App& app, float aspect, double t) {
    ExportJob& j = app.job;
    int vc = j.camUser, fc = j.camFile;
    if (j.camCuts && !app.cuts.empty()) {
        const int c = cutCameraAt(app, t);
        if (c >= 1000) { fc = c - 1000; vc = -1; } else { fc = -1; vc = c; }
    }
    const int keepA = app.activeCamera; const OrbitCamera keepO = app.orbit; const bool keepOrtho = app.orthoView;
    app.activeCamera = (fc >= 0 && fc < (int)app.scene.cameras.size()) ? fc : -1;
    if (app.activeCamera < 0) {
        if (vc >= 0 && vc < (int)app.userCameras.size()) { app.orbit = app.userCameras[vc].orbit; app.orthoView = false; }
        else { app.orbit = j.camOrbitKeyed ? app.perspOrbit : j.camOrbit; app.orthoView = j.camOrtho; }
    }
    CameraView cv = buildCamera(app, aspect);
    app.activeCamera = keepA; app.orbit = keepO; app.orthoView = keepOrtho;
    return cv;
}

static void beginExport(App& app, bool singleFrame, const std::string& folder, const std::string& base) {
    ExportJob& j = app.job;
    lockRenderCamera(app);
    j.active = true;
    j.rtFrame = false; j.rtDone = 0; j.rtTarget = 0; j.rtChunk = 1;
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
    ss = 1;
    if (app.exportHQ) {
        rs.msaa = 8; rs.shadowSize = 4096;
        ss = 2;
    }
    if (rs.rayTraced && rs.mode == 0) { ss = 1; rs.rtScale = 1.0f; }
    rs.grid = false;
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
    if (rs.rayTraced && rs.mode == 0) { app.renderer.rtWaitReady(); ex.rtReset = true; ex.rtSamples = std::max(1, rs.rtRenderSamples); ex.rtDenoiseNow = app.renderer.rtDenoise > 0; }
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
void finishVideo(App& app) {
    ExportJob& j = app.job;
    if (!j.video) return;
    if (j.video->close()) j.lastOutput = j.videoPath;
    else app.message = "The video encoder could not finish the MP4.";
    j.video.reset();
}

void stepExport(App& app) {
    ExportJob& j = app.job;
    if (!j.active) { finishVideo(app); return; }
    auto budgetEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(40);
    int ss = 1;
    RenderSettings rs = exportSettings(app, ss);
    std::vector<uint8_t> image;

    while (j.active && std::chrono::steady_clock::now() < budgetEnd) {
        const int fi = j.index % std::max(1, j.count);
        const bool repeat = j.index >= j.count;
        if (repeat && j.useCache && fi < (int)j.cache.size()) {
            if (j.video && !j.video->writeFrame(j.cache[fi].data(), app.exportW)) { app.message = "Writing the video failed (disk full?)."; j.video->close(); j.video.reset(); j.active = false; break; }
            j.index++;
            if (j.index >= j.total()) j.active = false;
            continue;
        }
        const bool rtJob = rs.rayTraced && rs.mode == 0;
        if (j.count > 1 && !(rtJob && j.rtFrame)) {
            double t = (j.startFrame + fi) / app.scene.fps;
            float angle = (app.exportTurntable && j.count > 1) ? 360.0f * fi / j.count : app.turntableAngle;
            computePose(app, t, angle);
            simulate(app, 1.0 / app.scene.fps, fi == 0);
            updateBounds(app);
        }
        const double camT = j.count > 1 ? (j.startFrame + fi) / app.scene.fps : j.stillTime;
        CameraView cam = jobCamera(app, (float)app.exportW / app.exportH, camT);
        if (rtJob) {
            // Ray traced: add samples in slices of ~30 ms, then hand the window back - the image builds up over
            // several app frames instead of freezing Stager (and tripping Windows' GPU timeout on long renders).
            // The pose and camera stay put meanwhile (the main loop leaves them alone while a job runs).
            app.renderer.rtWaitReady();
            app.renderer.ensureTarget(app.exportRT, app.exportW, app.exportH, rs.msaa);
            const bool first = !j.rtFrame;
            if (first) { j.rtFrame = true; j.rtDone = 0; j.rtTarget = std::max(1, rs.rtRenderSamples); }
            RenderExtras ex;
            ex.rtReset = first;
            // samples per app frame: grow while the window keeps up, halve when a frame took too long (the GPU's
            // real cost shows up as the time between our calls - the dispatches themselves return at once)
            const auto now = std::chrono::steady_clock::now();
            if (!first) {
                const double ms = std::chrono::duration<double, std::milli>(now - j.rtLast).count();
                if (ms < 45.0) j.rtChunk = std::min(64, j.rtChunk + std::max(1, j.rtChunk / 4));
                else if (ms > 90.0) j.rtChunk = std::max(1, j.rtChunk / 2);
            }
            j.rtLast = now;
            const int chunk = std::clamp(j.rtChunk, 1, j.rtTarget - j.rtDone);
            ex.rtSamples = chunk;
            RenderSettings lrs = lightsForModel(app, rs, app.poseAngle);
            addGlowLights(app, lrs);
            app.renderer.rtDenoiseTarget = j.rtTarget;
            const bool last = j.rtDone + chunk >= j.rtTarget;
            ex.rtDenoiseNow = last && app.renderer.rtDenoise > 0;
            app.renderer.render(app.exportRT, app.scene, buildInstances(app), lrs, cam, app.stageMin, app.stageMax, ex);
            j.rtDone += chunk;
            if (!last) break;   // more next frame
            j.rtFrame = false;
            if (!app.renderer.readPixels(app.exportRT, image)) { app.message = "Reading the frame back failed."; j.active = false; break; }
        } else if (!renderImage(app, buildInstances(app), rs, ss, cam, app.stageMin, app.stageMax, app.exportW, app.exportH, image)) {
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
        app.exportRT.release();
        if (j.count > 1) app.timeJumped = true;
        if (finished && app.message.empty()) {
            double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - j.started).count();
            char b[96];
            if (j.loops > 1) snprintf(b, sizeof(b), "%d frames x %d loops in %.0f s", j.count, j.loops, secs);
            else snprintf(b, sizeof(b), "%d frame%s in %.0f s", j.count, j.count == 1 ? "" : "s", secs);
            app.message = std::string("Render finished - ") + b + ".\n\nSaved: " +
                          (hadVideo && !j.lastOutput.empty() ? j.lastOutput : (j.folder + "\\" + j.baseName + "_####.png")) +
                          "\n\nthe Render tab has Play video / Open folder buttons.";
            FLASHWINFO fw = { sizeof(fw), app.hwnd, FLASHW_TRAY | FLASHW_TIMERNOFG, 3, 0 };
            FlashWindowEx(&fw);
        }
    }
}

// Turnaround sheet: the current pose from several angles side by side in one image,
// same scale in every view (orthographic by default, like a model sheet).
void renderTurnaround(App& app) {
    std::string folder = app.exportFolder[0] ? app.exportFolder : defaultRenderFolder();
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
        cam.fovY = 20.0f * kPi / 180.0f;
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
