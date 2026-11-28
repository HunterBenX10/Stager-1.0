#pragma once
// Vector tool icons and icon tiles.

// Tool icons: small shaded vector drawings, Maya-shelf style, so the modeling /
// UV / paint tools read at a glance instead of rows of text buttons. Everything is drawn with ImDrawList.
enum ToolIcon {
    TI_Select, TI_Move, TI_Rotate, TI_Scale, TI_Object, TI_Vertex, TI_Edge, TI_Face,
    TI_Extrude, TI_Bridge, TI_Loop, TI_Merge, TI_MergeCenter, TI_Fill, TI_Delete, TI_Flip, TI_Relax,
    TI_Soft, TI_QuadDraw, TI_Grow, TI_Shrink, TI_SelectAll,
    TI_Cube, TI_Sphere, TI_Cylinder, TI_Plane, TI_Cone, TI_Torus,
    TI_PlanarX, TI_PlanarY, TI_PlanarZ, TI_CylMap, TI_SphMap, TI_AutoMap,
    TI_Layout, TI_Normalize, TI_Rot90, TI_FlipU, TI_FlipV, TI_Shell, TI_Sew, TI_Unfold, TI_Texel, TI_Checker, TI_Udim,
    TI_Brush, TI_Eraser, TI_Smudge, TI_Projection, TI_UVEditor, TI_Frame, TI_Snap, TI_Paint3D, TI_Count
};
// Lay tiles out in rows that wrap to the width available
struct TileRow {
    float x0, avail, used = 0;
    TileRow() { x0 = ImGui::GetCursorPosX(); avail = ImGui::GetContentRegionAvail().x; }
    void next(float w) {   // call before each tile with its width
        const float sp = ImGui::GetStyle().ItemSpacing.x * 0.5f;
        if (used > 0 && used + sp + w <= avail) ImGui::SameLine(0, sp);
        else if (used > 0) { used = 0; }
        used += (used > 0 ? sp : 0) + w;
    }
};

bool iconTile(const char* id, int icon, const char* label, const char* tip, bool active = false, float size = 0.0f, bool enabled = true);
float tileWidth(const char* label, float size = 0.0f);
