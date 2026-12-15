// The application state: App and the data it owns.
#include "StagerApp.h"

void writePrefs(FILE* f) {
    if (!g_app) return;
    const App& a = *g_app;
    fprintf(f, "theme=%d\ncompact=%d\n", g_theme, (int)g_compact);
    fprintf(f, "snapAbsolute=%d\nworkspace=%d\nframeLimit=%d\nsmoothPlayback=%d\nlayoutVersion=%d\n", (int)a.snapAbsolute, g_workspace, a.frameLimit, (int)a.smoothPlayback, kLayoutVersion);
    fprintf(f, "gizmoSize=%g\nsnapStep=%g\nrotSnap=%g\norbitSpeed=%g\nzoomSpeed=%g\nuiScale=%g\ncacheMB=%d\n",
            a.gizmoSize, a.snapStep, a.rotSnap, a.orbitSpeed, a.zoomSpeed, a.uiScale, a.cacheMB);
    fprintf(f, "grid=%d\ngridOpacity=%g\ngridReach=%g\njointSize=%g\njointsXRay=%d\npowerSaver=%d\nmsaa=%d\nbackfaceCulling=%d\n",
            (int)a.settings.grid, a.settings.gridOpacity, a.settings.gridReach, a.settings.jointSize, (int)a.settings.jointsXRay,
            (int)a.powerSaver, a.settings.msaa, (int)a.settings.backfaceCulling);
}

void applyPrefs(App& a) {
    auto f = [](const char* k, float& v) { auto it = g_prefKV.find(k); if (it != g_prefKV.end()) v = (float)std::atof(it->second.c_str()); };
    auto i = [](const char* k, int& v) { auto it = g_prefKV.find(k); if (it != g_prefKV.end()) v = std::atoi(it->second.c_str()); };
    auto b = [](const char* k, bool& v) { auto it = g_prefKV.find(k); if (it != g_prefKV.end()) v = std::atoi(it->second.c_str()) != 0; };
    b("snapAbsolute", a.snapAbsolute); b("smoothPlayback", a.smoothPlayback);
    { int w = 0; i("workspace", w); w = std::clamp(w, 0, 7); g_workspace = (w == 4 || w == 5) ? 0 : w == 6 ? 2 : w; }
    i("frameLimit", a.frameLimit);
    i("theme", g_theme); applyThemeColors(g_theme);
    { bool c = g_compact; b("compact", c); if (c != g_compact) { g_compact = c; reapplyTheme(); } }
    i("layoutVersion", g_layoutVersion);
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
