// Render panel: output, resolution, frames and quality.
#include "StagerApp.h"
#include "VisualsPanel.h"

// Render
// The page's contents: in its own window, or in the Properties when its Stage row is selected
void renderPanel(App& app) {
    ExportJob& j = app.job;
    const char* formats[] = { "MP4 video", "PNG frames", "MP4 + PNG frames" };

    // The main action first.
    if (j.active) {
        double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - j.started).count();
        char overlay[96];
        // ray traced: progress counts the samples of the frame in progress too
        const double part = j.rtTarget > 0 ? std::clamp((double)j.rtDone / j.rtTarget, 0.0, 1.0) : 0.0;
        const double done = j.index + (j.rtFrame ? part : 0.0);
        if (j.rtTarget > 0 && j.total() == 1) snprintf(overlay, sizeof(overlay), "%d / %d samples", j.rtDone, j.rtTarget);
        else if (j.rtTarget > 0) snprintf(overlay, sizeof(overlay), "frame %d / %d  -  %d / %d samples", j.index + 1, j.total(), j.rtDone, j.rtTarget);
        else snprintf(overlay, sizeof(overlay), "%d / %d", j.index, j.total());
        ImGui::ProgressBar((float)(done / j.total()), ImVec2(-1, 0), overlay);
        if (done > 0.02) ImGui::Text("~%.0f s left%s", secs / done * (j.total() - done), j.video ? "  (encoding MP4 as it goes)" : "");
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
        {
            // Render camera: what renders look through (fixed when the render starts - the viewport stays free)
            std::string cur = "Current view";
            if (app.renderCam >= 1000 && app.renderCam - 1000 < (int)app.scene.cameras.size()) cur = app.scene.cameras[app.renderCam - 1000].name;
            else if (app.renderCam >= 0 && app.renderCam < (int)app.userCameras.size()) cur = app.userCameras[app.renderCam].name;
            else app.renderCam = -1;
            if (lBeginCombo("Camera", cur.c_str())) {
                if (ImGui::Selectable("Current view", app.renderCam < 0)) app.renderCam = -1;
                for (int i = 0; i < (int)app.userCameras.size(); i++)
                    if (ImGui::Selectable((app.userCameras[i].name + "##rc" + std::to_string(i)).c_str(), app.renderCam == i)) app.renderCam = i;
                for (int i = 0; i < (int)app.scene.cameras.size(); i++)
                    if (ImGui::Selectable((app.scene.cameras[i].name + "  (from file)##rf" + std::to_string(i)).c_str(), app.renderCam == 1000 + i)) app.renderCam = 1000 + i;
                ImGui::EndCombo();
            }
            helpMarker("The camera renders look through. Current view: whatever the viewport looks through when you press Render "
                       "(camera cuts included). Either way it's locked for the whole render - orbit or switch cameras meanwhile, "
                       "the render isn't affected.");
        }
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
        lCheckbox("Show render frame in viewport", &app.matchRenderAspect);
        helpMarker("Crops the viewport to the render's aspect ratio so you can frame the shot.");
        lInputText("Folder", app.exportFolder, sizeof(app.exportFolder));
        helpMarker("Where renders go. Leave empty for the default (Documents\\Stager\\Renders).");
        if (ImGui::SmallButton("Browse...")) {
            std::string cur = app.exportFolder[0] ? app.exportFolder : defaultRenderFolder();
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
            ImGui::TextDisabled("%lld frames, %.1f s, about %.0f MB", total, secs, mb);
            if (total > 3000 || mb > 500) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.65f, 0.25f, 1.0f));
                ImGui::TextWrapped("Warning: that's a %s video. Fewer loops, a lower resolution or Standard bitrate keeps it smaller.", mb > 2000 ? "very big" : total > 3000 ? "long" : "big");
                ImGui::PopStyleColor();
            }
        }
        endSection();
    }
    if (beginSection("Ray tracing")) {
        // path traced renders (as Marmoset keeps them with its render settings): on/off, bounces, samples, denoiser
        RenderSettings& rs = app.settings;
        bool rt = rs.mode == 0 && rs.rayTraced;
        if (lCheckbox("Ray traced", &rt)) { if (rt) { rs.mode = 0; setRayTraced(app, true); } else rs.rayTraced = false; }
        helpMarker("Path traced lighting: soft shadows from every light's size, real reflections and bounce light.\nThe viewport refines while nothing moves; renders and exports use the samples below.");
        if (rt) {
            rayTracingFields(app);
            lSliderInt("Render samples", &rs.rtRenderSamples, 4, 2048);
            helpMarker("Samples per rendered frame. 32-64 for previews, 256+ for clean finals. Time grows with the count.");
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
        if (ImGui::Button("Render turnaround")) renderTurnaround(app);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The current pose from several angles, side by side in one PNG.");
        endSection();
    }
}

void renderWindow(App& app) {
    if (!app.showExport) return;
    if (g_focusTab && std::strcmp(g_focusTab, "###render") == 0) { ImGui::SetNextWindowFocus(); }
    if (!ImGui::Begin(IL(IC_VIDEO, "Render###render"), &app.showExport)) { ImGui::End(); return; }
    renderPanel(app);
    ImGui::End();
}
