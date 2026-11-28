#pragma once
// Single-file WebGL viewer export.

// Importing into a scene that already has something: ask whether to add it or replace
inline std::string g_importAsk;

void exportWebViewerDialog(App& app);
void addToScene(App& app, const std::string& p);
void addBuiltin(App& app, const char* id);
