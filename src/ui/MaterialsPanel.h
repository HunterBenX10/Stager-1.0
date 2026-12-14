#pragma once
// Material presets, material balls and the material editor.

// Materials: presets and thumbnail keys
inline const char* kMaterialPresets[] = { "Default", "Skin", "Plastic (glossy)", "Metal", "Car paint / lacquer", "Cloth / fabric",
                                          "Hair (realistic)", "Stylized hair", "Eye wet layer (clear)", "Velvet", "Iridescent (soap / oil)", "Iridescent metal",
                                          "Glass", "Crystal / diamond (dispersion)", "Water", "Eye cornea (clear)", "Eye sclera (glossy, opaque)",
                                          "Skin (stylized)", "Skin (dark)", "Lips", "Jade", "Wax / soap" };

// The order the presets are listed in (saved scenes keep the index above, so new ones go on the end
// of that list - this keeps related ones together in the menus)
inline const int kMaterialPresetOrder[] = { 0, 1, 17, 18, 19, 2, 3, 4, 5, 9, 6, 7, 8, 15, 16, 12, 13, 14, 10, 11, 20, 21 };
static_assert(sizeof(kMaterialPresetOrder) / sizeof(int) == sizeof(kMaterialPresets) / sizeof(const char*), "every preset listed once");
void applyMaterialPreset(Material& m, int p);
void materialsWindow(App& app);
