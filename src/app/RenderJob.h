#pragma once
// Frame export: playblast / high-quality frames to PNG and MP4.

// Export (playblast / high quality frames -> PNG -> MP4)
// Before rendering over files that are already there: ask (Overwrite / Keep both / Cancel).
struct PendingExport { bool ask = false; bool single = false; std::string base, folder, existing; };

double videoMbps(int w, int h, double fps, int quality);
void startExport(App& app, bool singleFrame);
void overwritePrompt(App& app);
void finishVideo(App& app);
void stepExport(App& app);
void renderTurnaround(App& app);
