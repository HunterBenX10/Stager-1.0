// Physics panel: cloth, hair springs, colliders and caching.
#include "StagerApp.h"

// Physics
// Pin the top of a cloth mesh (capes, flags, skirts at the waist): the highest points become black.
void pinClothTop(App& app, int mi, float fraction) {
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

// The page's contents: in its own window, or in the Properties when its Stage row is selected
void physicsPanel(App& app) {
    Physics& ph = app.physics;
    PhysicsSettings& p = ph.settings;
    if (ph.clothMeshes.size() < app.scene.meshes.size()) ph.clothMeshes.resize(app.scene.meshes.size());
    ph.meshColliders.resize(app.scene.meshes.size(), 0);
    // on / off, reset, bake: one row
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
    {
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
    if (clothN != 0 || chainN != 0)
        ImGui::TextDisabled("%d cloth, %d swinging chains", clothN, chainN);
    ImGui::Separator();

    // Cloth
    if (beginSection("Cloth")) {
        const bool meshSel = app.selKind == App::SelMesh && app.selIndex >= 0 && app.selIndex < (int)app.scene.meshes.size();
        const bool selIsCloth = meshSel && ph.clothMeshes[app.selIndex].enabled;
        if (meshSel && !selIsCloth) {
            if (ImGui::Button(("Make " + app.scene.meshes[app.selIndex].name + " cloth").c_str())) { startPaint(app, app.selIndex, 0); ph.markDirty(); }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Starts all pinned (black). Paint white where it hangs loose,\nor press Loose everywhere and pin just the top.");
        }
        for (size_t mi = 0; mi < app.scene.meshes.size(); mi++) {
            ClothMeshSettings& cs = ph.clothMeshes[mi];
            const Mesh& mesh = app.scene.meshes[mi];
            if (mesh.colorSetNames.empty()) continue;
            bool clothSet = false;
            for (const std::string& n : mesh.colorSetNames) clothSet |= n.find("cloth") != std::string::npos;
            if (!cs.enabled && !clothSet) continue;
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
            if (ph.wiggleMeshes.size() < ph.clothMeshes.size()) ph.wiggleMeshes.resize(ph.clothMeshes.size());
            WiggleSettings& ws = ph.wiggleMeshes[mi];
            {
                const char* motions[] = { "Cloth (hangs, folds)", "Wiggle (secondary motion)" };
                changed |= lCombo("Motion", &ws.on, motions, 2);
                helpMarker("Cloth: hangs with gravity and folds (capes, skirts).\nWiggle: lags behind the body on a spring and catches up - hair and loose bits in games.\nPaint (or Pin top) still sets what's held (black) and what's free (white).");
            }
            if (ws.on == 1) {
                changed |= lSliderFloat("Stiffness", &ws.stiffness, 0.02f, 1.0f, "%.2f");
                changed |= lSliderFloat("Damping", &ws.damping, 0.0f, 1.0f, "%.2f");
                changed |= lSliderFloat("Droop", &ws.gravity, 0.0f, 1.0f, "%.2f");
            }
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
    // Hair & tails (spring joints)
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
    // Colliders
    if (beginSection("Colliders", false)) {
        if (lCheckbox("Body (automatic)", &p.bodyColliders)) ph.markDirty();
        helpMarker("Capsules around each bone of the skinned body, so cloth and hair don't go through it.");
        lCheckbox("Floor", &p.groundCollision);
        lCheckbox("Show colliders", &p.showColliders);
        lSliderFloat("Body collider size", &p.colliderScale, 0.5f, 1.5f, "%.2fx");
        {
            ImGui::Spacing();
            ImGui::TextUnformatted("Mesh colliders");
            ImGui::SameLine();
            helpMarker("Tick a mesh and cloth / hair collide with its real surface - the head, a visor, a hood -\ninstead of (or as well as) capsules. Animated meshes collide in their current pose.\nEach point stays on the side of the surface it started on, so hair under a visor stays under it.\nOnly the part near the cloth is used. Fast limbs are still best on capsules (thin cloth can be punched through in one frame).");
            if (ph.meshColliders.size() < app.scene.meshes.size()) ph.meshColliders.resize(app.scene.meshes.size(), 0);
            int shown = 0;
            for (int mi = 0; mi < (int)app.scene.meshes.size(); mi++) {
                const Mesh& me = app.scene.meshes[mi];
                if (me.deleted || me.stage) continue;
                if (mi < (int)ph.clothMeshes.size() && ph.clothMeshes[mi].enabled) continue;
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
    // Wind and gravity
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
}

void physicsWindow(App& app) {
    if (!app.showPhysics) return;
    if (g_focusTab && std::strcmp(g_focusTab, "###physics") == 0) { ImGui::SetNextWindowFocus(); }
    if (!ImGui::Begin(IL(IC_BOLT, "Physics###physics"), &app.showPhysics)) { ImGui::End(); return; }
    physicsPanel(app);
    ImGui::End();
}
