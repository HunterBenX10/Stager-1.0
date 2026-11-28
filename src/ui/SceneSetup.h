#pragma once
// Scene setup: object roles, imported lights and cameras.

// Scene setup: what each object is (character, prop, set, cloth, VFX), lights and cameras from the file
inline const char* kRoleNames[] = { "Character", "Prop", "Set / environment", "Cloth", "VFX" };

void roleFlags(Mesh& m);
void setMeshRole(App& app, int mi, int role);
void sceneSetupWindow(App& app);
void openAny(App& app, const std::string& p);
void openSceneDialog(App& app);
