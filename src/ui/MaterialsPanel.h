#pragma once
// Material presets, material balls and the material editor.

// Materials: presets and thumbnail keys
inline const char* kMaterialPresets[] = { "Default", "Skin", "Plastic (glossy)", "Metal", "Car paint / lacquer", "Cloth / fabric",
                                          "Hair (realistic)", "Stylized hair", "Eye wet layer (clear)", "Velvet", "Iridescent (soap / oil)", "Iridescent metal",
                                          "Glass", "Crystal / diamond (dispersion)", "Water", "Eye cornea (clear)", "Eye sclera (glossy, opaque)",
                                          "Skin (stylized)", "Skin (dark)", "Lips", "Jade", "Wax / soap" };

// The presets shown, in order (saved scenes keep the index above, so retired ones stay in that list -
// old scenes still load - they're just not offered any more)
inline const int kMaterialPresetOrder[] = { 0, 1, 2, 3, 4, 5, 9, 6, 7, 12, 10, 11, 20, 21 };
void applyMaterialPreset(Material& m, int p);
void materialsWindow(App& app);
