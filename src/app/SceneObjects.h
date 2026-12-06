#pragma once
// Lights, colliders and other objects added to the scene.

void textureSlot(App& app, Material& m, const char* label, int slot, bool srgb, const char* tip);
void mapSlot(App& app, Material& m, const char* label, int& t, int offBit, bool srgb, bool oneValue, uint8_t* channel, const char* tip, bool normalMap = false);
int detectNormalMap(App& app, Material& m, int tex, bool detail);
void iconImage(int id, float size);
int lightIcon(int t);
bool sceneIcons(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool allowClick);
bool iconButton(const char* id, int icon, bool on, const char* tip, float size = 0);
void toolbarSeparator();
void aimLight(App& app, ExtraLight& l);
void addLight(App& app, int type);
void deleteLight(App& app, int i);
bool loadHdri(App& app, const std::string& path);
void hdriDialog(App& app);
void lightLines(const App& app, std::vector<Vec3>& out);
