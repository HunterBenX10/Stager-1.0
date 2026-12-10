#pragma once
// Scene files (.stager) and packaged stages (.stage): new, open, save, recent files.

bool fileExists(const std::string& p);
std::string nameOf(const std::string& p);
void addRecent(const std::string& path);
void meshesChanged(App& app);
void importPropDialog(App& app);
inline const int kStagePresetCount = 5;
extern const char* const kStagePresetNames[kStagePresetCount];
void newFromPreset(App& app, int preset);
void newScene(App& app);
void saveSceneAs(App& app);
void saveScene(App& app);
void markClean(App& app);
bool docDirty(App& app);
void guardUnsaved(App& app, std::function<void()> fn);
void unsavedPrompt(App& app);
bool openScene(App& app, const std::string& path);
bool openStage(App& app, const std::string& path);
bool registerStageFiles(bool force);
void associateStageFiles(App& app);
void addViewmodelSet(App& app, bool withGun);
