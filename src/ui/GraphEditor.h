#pragma once
// Graph Editor: keyed attributes as editable curves.

// Graph Editor (Maya-like): the selection's keyed attributes as curves. Move keys, change tangents.
inline bool g_graphFocused = false;

int copyKeys(App& app, bool selectedOnly, const std::string& obj, double atTime, bool cut);
int pasteKeys(App& app, double at, const std::string& obj);
void graphEditorWindow(App& app);
