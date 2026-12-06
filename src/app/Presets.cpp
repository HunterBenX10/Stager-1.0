// Look presets (lighting and render settings).
#include "StagerApp.h"

// Presets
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
    d.wireframe = s.wireframe; d.wireXray = s.wireXray; std::memcpy(d.wireColor, s.wireColor, sizeof(d.wireColor)); d.wireOpacity = s.wireOpacity; d.wireInRenders = s.wireInRenders;
    d.smear = s.smear; d.smearStrength = s.smearStrength; d.smearThreshold = s.smearThreshold; d.smearJagged = s.smearJagged; d.smearDensity = s.smearDensity; d.smearLength = s.smearLength;
    d.skyLighting = s.skyLighting; d.gridOpacity = s.gridOpacity; d.gridReach = s.gridReach;
    d.clayRoughness = s.clayRoughness; std::memcpy(d.clayColor, s.clayColor, sizeof(d.clayColor));
    s = d;
}

// Studio: the neutral defaults (dark studio, three-point light).
void presetStudio(RenderSettings& s) {
    presetBase(s);
    s.key.intensity = 1.1f; s.fill.intensity = 0.4f; s.rim.intensity = 1.2f;
    s.ambient = 0.45f;
}

// Dramatic: dark and contrasty - strong low key and rim, very little fill.
void presetDramatic(RenderSettings& s) {
    presetBase(s);
    s.key = { 75, 30, 2.6f, { 1.0f, 0.95f, 0.88f } };
    s.fill.intensity = 0.12f;
    s.rim.intensity = 2.2f;
    s.ambient = 0.35f;
    s.floorColor[0] = s.floorColor[1] = s.floorColor[2] = 0.24f;
}

// Soft: bright and soft - low contrast, soft shadows on light grey.
void presetSoft(RenderSettings& s) {
    presetBase(s);
    s.key.intensity = 1.5f;
    s.key.pitch = 60;
    s.key.softness = 10.0f;
    s.rim.intensity = 1.0f;
    s.ambient = 0.8f;
    applyBackgroundPreset(s, 1);
}

// Game-reel look: a lit grid floor fading into a navy studio (Clay is a separate switch).
void presetReel(RenderSettings& s) {
    presetBase(s);
    s.mode = 0;
    s.floorStyle = 1;
    s.grid = false;
    applyBackgroundPreset(s, 3);
    s.floorColor[0] = 0.05f; s.floorColor[1] = 0.075f; s.floorColor[2] = 0.13f;
    s.key = { 20, 55, 2.6f, { 1.0f, 0.97f, 0.93f } };
    s.fill = { -80, 15, 0.5f, { 0.6f, 0.7f, 0.9f } };
    s.rim = { 175, 30, 2.8f, { 0.75f, 0.85f, 1.0f } };
    s.skyColor[0] = 0.35f; s.skyColor[1] = 0.45f; s.skyColor[2] = 0.60f;
    s.groundColor[0] = 0.25f; s.groundColor[1] = 0.27f; s.groundColor[2] = 0.30f;
    s.ambient = 0.55f;
    s.key.softness = 4.0f;
}

void presetAnime(RenderSettings& s) {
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

// Background preset + a floor colour that sits in it (the floor hazes into the background).
void setBackground(RenderSettings& s, int preset) {
    static int floorBefore = -1;
    if (preset == 5 && s.bgPreset != 5) { floorBefore = s.floorStyle; s.floorStyle = 0; }
    else if (preset != 5 && s.bgPreset == 5 && floorBefore >= 0) s.floorStyle = floorBefore;
    applyBackgroundPreset(s, preset);
    const float floors[4][3] = { { 0.30f, 0.30f, 0.31f }, { 0.60f, 0.61f, 0.64f }, { 0.72f, 0.715f, 0.70f }, { 0.19f, 0.225f, 0.285f } };
    if (preset >= 0 && preset < 4) for (int i = 0; i < 3; i++) s.floorColor[i] = floors[preset][i];
    if (preset == 3) s.floorStyle = 1;
}
