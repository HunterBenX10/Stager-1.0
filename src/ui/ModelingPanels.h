#pragma once
// Modeling shelf and toolkit panels, UV checker and brush settings.

// UV checker preview on the meshes (Maya's UV checker): the colour grid (A1..H8) or black and white
inline int g_checker = 0;   // 0 off, 1 colour grid, 2 black and white
inline ID3D11ShaderResourceView* g_checkerSRV[3] = { nullptr, nullptr, nullptr };
// The tool tiles shared by the shelf and the toolkit
enum ShelfCmd { SC_None, SC_Object, SC_Vertex, SC_Edge, SC_Face, SC_Select, SC_Move, SC_Rotate, SC_Scale, SC_Extrude, SC_Bridge, SC_Loop, SC_Merge, SC_MergeC,
                SC_Fill, SC_Delete, SC_Flip, SC_Relax, SC_Soft, SC_Quad, SC_Grow, SC_Shrink, SC_All, SC_Paint, SC_UV, SC_Frame };
struct ShelfItem { int cmd, icon; const char* label; const char* tip; };

bool checkerCombo(App& app, float w);
void brushPanel(App& app, bool inUV);
void runShelf(App& app, int cmd);
bool shelfActive(int cmd, App& app);
bool shelfEnabled(int cmd);
void modelShelf(App& app);
void modelingWindow(App& app);
