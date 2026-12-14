#pragma once
// Material presets, material balls and the material editor.

// Materials: presets and thumbnail keys
inline const char* kMaterialPresets[] = { "Default", "Skin", "Plastic (glossy)", "Metal", "Car paint / lacquer", "Cloth / fabric",
                                          "Hair (realistic)", "Stylized hair", "Eye wet layer (clear)", "Velvet", "Iridescent (soap / oil)", "Iridescent metal",
                                          "Glass", "Crystal / diamond (dispersion)", "Water", "Eye cornea (clear)", "Eye sclera (glossy, opaque)",
                                          "Skin (stylized)", "Skin (dark)", "Lips", "Jade", "Wax / soap" };

void applyMaterialPreset(Material& m, int p);
void materialsWindow(App& app);
