// ============================================================================
// Tool icons (included into main.cpp): small shaded vector drawings, Maya-shelf style, so the modeling /
// UV / paint tools read at a glance instead of rows of text buttons. Everything is drawn with ImDrawList.
// ============================================================================
enum ToolIcon {
    TI_Select, TI_Move, TI_Rotate, TI_Scale, TI_Object, TI_Vertex, TI_Edge, TI_Face,
    TI_Extrude, TI_Bridge, TI_Loop, TI_Merge, TI_MergeCenter, TI_Fill, TI_Delete, TI_Flip, TI_Relax,
    TI_Soft, TI_QuadDraw, TI_Grow, TI_Shrink, TI_SelectAll,
    TI_Cube, TI_Sphere, TI_Cylinder, TI_Plane, TI_Cone, TI_Torus,
    TI_PlanarX, TI_PlanarY, TI_PlanarZ, TI_CylMap, TI_SphMap, TI_AutoMap,
    TI_Layout, TI_Normalize, TI_Rot90, TI_FlipU, TI_FlipV, TI_Shell, TI_Sew, TI_Unfold, TI_Texel, TI_Checker, TI_Udim,
    TI_Brush, TI_Eraser, TI_Smudge, TI_Projection, TI_UVEditor, TI_Frame, TI_Snap, TI_Paint3D, TI_Count
};
static ImU32 icMix(ImU32 c, float k) {   // brighten (k > 1) / darken (k < 1)
    ImVec4 v = ImGui::ColorConvertU32ToFloat4(c);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(std::min(1.0f, v.x * k), std::min(1.0f, v.y * k), std::min(1.0f, v.z * k), v.w));
}
static void icCube(ImDrawList* dl, ImVec2 c, float s, ImU32 col) {   // an isometric cube: lit top, mid left, dark right
    const float h = s * 0.5f, q = s * 0.29f;
    ImVec2 top(c.x, c.y - h), l(c.x - h, c.y - h + q), r(c.x + h, c.y - h + q), m(c.x, c.y - h + 2 * q);
    ImVec2 lb(l.x, l.y + s * 0.58f), rb(r.x, r.y + s * 0.58f), mb(m.x, m.y + s * 0.58f);
    ImVec2 topF[4] = { top, r, m, l }, leftF[4] = { l, m, mb, lb }, rightF[4] = { m, r, rb, mb };
    dl->AddConvexPolyFilled(topF, 4, icMix(col, 1.35f));
    dl->AddConvexPolyFilled(leftF, 4, col);
    dl->AddConvexPolyFilled(rightF, 4, icMix(col, 0.62f));
    const ImU32 e = IM_COL32(20, 22, 28, 220);
    dl->AddPolyline(topF, 4, e, ImDrawFlags_Closed, 1.2f);
    dl->AddLine(m, mb, e, 1.2f); dl->AddLine(l, lb, e, 1.2f); dl->AddLine(r, rb, e, 1.2f);
    dl->AddLine(lb, mb, e, 1.2f); dl->AddLine(mb, rb, e, 1.2f);
}
static void icSphere(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
    for (int i = 6; i >= 0; i--) {   // dark rim to a light middle, the light from the top left
        float t = i / 6.0f;
        ImVec2 cc(c.x - r * 0.25f * (1 - t), c.y - r * 0.25f * (1 - t));
        dl->AddCircleFilled(cc, r * (0.35f + 0.65f * t), icMix(col, 0.6f + 0.75f * (1 - t)), 24);
    }
    dl->AddCircleFilled(ImVec2(c.x - r * 0.35f, c.y - r * 0.35f), r * 0.16f, IM_COL32(255, 255, 255, 200), 12);
    dl->AddCircle(c, r, IM_COL32(20, 22, 28, 200), 24, 1.2f);
}
static void icCylinder(ImDrawList* dl, ImVec2 c, float s, ImU32 col) {
    const float rx = s * 0.36f, ry = s * 0.13f, h = s * 0.56f;
    ImVec2 t(c.x, c.y - h * 0.5f), b(c.x, c.y + h * 0.5f);
    dl->AddRectFilledMultiColor(ImVec2(c.x - rx, t.y), ImVec2(c.x + rx, b.y), icMix(col, 1.1f), icMix(col, 0.55f), icMix(col, 0.55f), icMix(col, 1.1f));
    dl->AddEllipseFilled(b, ImVec2(rx, ry), icMix(col, 0.75f));
    dl->AddEllipseFilled(t, ImVec2(rx, ry), icMix(col, 1.4f));
    const ImU32 e = IM_COL32(20, 22, 28, 220);
    dl->AddEllipse(t, ImVec2(rx, ry), e, 0, 0, 1.2f);
    dl->AddLine(ImVec2(c.x - rx, t.y), ImVec2(c.x - rx, b.y), e, 1.2f);
    dl->AddLine(ImVec2(c.x + rx, t.y), ImVec2(c.x + rx, b.y), e, 1.2f);
    dl->PathArcTo(b, rx, 0, 3.14159f, 16); dl->PathStroke(e, 0, 1.2f);
}
static void icArrow(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float th) {
    float dx = b.x - a.x, dy = b.y - a.y, l = std::sqrt(dx * dx + dy * dy);
    if (l < 1e-3f) return;
    dx /= l; dy /= l;
    const float hl = th * 3.2f;
    ImVec2 base(b.x - dx * hl, b.y - dy * hl);
    dl->AddLine(a, base, col, th);
    dl->AddTriangleFilled(b, ImVec2(base.x - dy * hl * 0.6f, base.y + dx * hl * 0.6f), ImVec2(base.x + dy * hl * 0.6f, base.y - dx * hl * 0.6f), col);
}
static void icQuad(ImDrawList* dl, ImVec2 a, ImVec2 b, ImVec2 c, ImVec2 d, ImU32 fill, ImU32 edge, float th = 1.3f) {
    ImVec2 p[4] = { a, b, c, d };
    dl->AddConvexPolyFilled(p, 4, fill);
    dl->AddPolyline(p, 4, edge, ImDrawFlags_Closed, th);
}
static void icText(ImDrawList* dl, ImVec2 c, float size, ImU32 col, const char* t) {
    ImFont* f = ImGui::GetFont();
    const float fs = size;
    ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, t);
    dl->AddText(f, fs, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), col, t);
}
// Draw icon `id` into the square at `p` (top-left) of side `s`
static void drawToolIcon(ImDrawList* dl, int id, ImVec2 p, float s) {
    const ImVec2 c(p.x + s * 0.5f, p.y + s * 0.5f);
    const ImU32 blue = IM_COL32(80, 150, 240, 255), grey = IM_COL32(170, 175, 190, 255), orange = IM_COL32(255, 150, 40, 255),
                green = IM_COL32(90, 205, 120, 255), red = IM_COL32(235, 70, 60, 255), yellow = IM_COL32(250, 210, 60, 255),
                white = IM_COL32(240, 242, 248, 255), dark = IM_COL32(20, 22, 28, 230), purple = IM_COL32(170, 110, 240, 255);
    const float th = std::max(1.5f, s * 0.07f);
    auto P = [&](float x, float y) { return ImVec2(p.x + x * s, p.y + y * s); };
    // a flat face (a quad in perspective) used by the component icons
    auto faceQ = [&](ImU32 fill) { icQuad(dl, P(0.18f, 0.35f), P(0.62f, 0.22f), P(0.84f, 0.62f), P(0.38f, 0.8f), fill, dark); };
    switch (id) {
    case TI_Select: {
        ImVec2 pts[7] = { P(0.28f, 0.14f), P(0.28f, 0.80f), P(0.43f, 0.65f), P(0.55f, 0.90f), P(0.66f, 0.85f), P(0.54f, 0.60f), P(0.75f, 0.60f) };
        dl->AddConcavePolyFilled(pts, 7, white); dl->AddPolyline(pts, 7, dark, ImDrawFlags_Closed, 1.3f); break;
    }
    case TI_Move:
        icArrow(dl, c, P(0.92f, 0.5f), red, th); icArrow(dl, c, P(0.5f, 0.08f), green, th); icArrow(dl, c, P(0.18f, 0.82f), blue, th);
        dl->AddCircleFilled(c, s * 0.08f, yellow); break;
    case TI_Rotate:
        dl->AddEllipse(c, ImVec2(s * 0.38f, s * 0.38f), blue, 0, 32, th);
        dl->AddEllipse(c, ImVec2(s * 0.38f, s * 0.14f), red, 0, 32, th);
        dl->AddEllipse(c, ImVec2(s * 0.14f, s * 0.38f), green, 0, 32, th); break;
    case TI_Scale:
        dl->AddLine(c, P(0.85f, 0.5f), red, th); dl->AddRectFilled(P(0.78f, 0.43f), P(0.92f, 0.57f), red);
        dl->AddLine(c, P(0.5f, 0.15f), green, th); dl->AddRectFilled(P(0.43f, 0.08f), P(0.57f, 0.22f), green);
        dl->AddLine(c, P(0.22f, 0.78f), blue, th); dl->AddRectFilled(P(0.13f, 0.73f), P(0.27f, 0.87f), blue);
        dl->AddRectFilled(P(0.43f, 0.43f), P(0.57f, 0.57f), yellow); break;
    case TI_Object: icCube(dl, c, s * 0.72f, grey); break;
    case TI_Vertex:
        faceQ(IM_COL32(90, 95, 110, 255));
        for (ImVec2 q : { P(0.18f, 0.35f), P(0.62f, 0.22f), P(0.84f, 0.62f), P(0.38f, 0.8f) }) dl->AddRectFilled(ImVec2(q.x - s * 0.07f, q.y - s * 0.07f), ImVec2(q.x + s * 0.07f, q.y + s * 0.07f), orange);
        break;
    case TI_Edge: faceQ(IM_COL32(90, 95, 110, 255)); dl->AddLine(P(0.62f, 0.22f), P(0.84f, 0.62f), orange, th * 1.4f); break;
    case TI_Face: faceQ(icMix(orange, 0.9f)); break;
    case TI_Extrude:
        icQuad(dl, P(0.12f, 0.62f), P(0.52f, 0.50f), P(0.88f, 0.70f), P(0.46f, 0.86f), IM_COL32(90, 95, 110, 255), dark);
        icQuad(dl, P(0.12f, 0.30f), P(0.52f, 0.18f), P(0.88f, 0.38f), P(0.46f, 0.54f), icMix(orange, 0.95f), dark);
        dl->AddLine(P(0.12f, 0.30f), P(0.12f, 0.62f), dark, 1.2f); dl->AddLine(P(0.46f, 0.54f), P(0.46f, 0.86f), dark, 1.2f); dl->AddLine(P(0.88f, 0.38f), P(0.88f, 0.70f), dark, 1.2f);
        icArrow(dl, P(0.5f, 0.42f), P(0.5f, 0.06f), yellow, th); break;
    case TI_Bridge:
        icQuad(dl, P(0.06f, 0.3f), P(0.3f, 0.3f), P(0.3f, 0.75f), P(0.06f, 0.75f), IM_COL32(90, 95, 110, 255), dark);
        icQuad(dl, P(0.7f, 0.3f), P(0.94f, 0.3f), P(0.94f, 0.75f), P(0.7f, 0.75f), IM_COL32(90, 95, 110, 255), dark);
        icQuad(dl, P(0.3f, 0.36f), P(0.7f, 0.36f), P(0.7f, 0.69f), P(0.3f, 0.69f), icMix(orange, 0.9f), dark); break;
    case TI_Loop:
        icQuad(dl, P(0.1f, 0.25f), P(0.9f, 0.25f), P(0.9f, 0.78f), P(0.1f, 0.78f), IM_COL32(90, 95, 110, 255), dark);
        dl->AddLine(P(0.5f, 0.18f), P(0.5f, 0.85f), yellow, th * 1.3f); break;
    case TI_Merge:
        for (ImVec2 q : { P(0.2f, 0.25f), P(0.8f, 0.25f), P(0.2f, 0.78f), P(0.8f, 0.78f) }) { icArrow(dl, q, ImVec2((q.x + c.x) * 0.5f, (q.y + c.y) * 0.5f), grey, th * 0.8f); }
        dl->AddCircleFilled(c, s * 0.1f, orange); break;
    case TI_MergeCenter:
        dl->AddCircleFilled(P(0.22f, 0.5f), s * 0.08f, grey); dl->AddCircleFilled(P(0.78f, 0.5f), s * 0.08f, grey);
        icArrow(dl, P(0.3f, 0.5f), P(0.45f, 0.5f), grey, th * 0.8f); icArrow(dl, P(0.7f, 0.5f), P(0.55f, 0.5f), grey, th * 0.8f);
        dl->AddCircleFilled(c, s * 0.08f, orange); break;
    case TI_Fill: {
        ImVec2 hx[6]; for (int i = 0; i < 6; i++) { float a = i * 1.0472f; hx[i] = ImVec2(c.x + std::cos(a) * s * 0.38f, c.y + std::sin(a) * s * 0.38f); }
        dl->AddConvexPolyFilled(hx, 6, icMix(green, 0.85f)); dl->AddPolyline(hx, 6, dark, ImDrawFlags_Closed, 1.3f); break;
    }
    case TI_Delete:
        faceQ(IM_COL32(90, 95, 110, 255));
        dl->AddLine(P(0.25f, 0.25f), P(0.75f, 0.75f), red, th * 1.4f); dl->AddLine(P(0.75f, 0.25f), P(0.25f, 0.75f), red, th * 1.4f); break;
    case TI_Flip:
        faceQ(IM_COL32(90, 95, 110, 255));
        icArrow(dl, P(0.5f, 0.55f), P(0.5f, 0.1f), yellow, th); icArrow(dl, P(0.55f, 0.45f), P(0.55f, 0.92f), blue, th); break;
    case TI_Relax:
        for (int k = 0; k < 3; k++) {
            float y = 0.3f + k * 0.2f;
            dl->PathClear();
            for (int i = 0; i <= 12; i++) { float x = 0.1f + i * 0.8f / 12; dl->PathLineTo(P(x, y + 0.06f * std::sin(i * 1.1f + k) * (k == 1 ? 0.3f : 1.0f))); }
            dl->PathStroke(k == 1 ? green : grey, 0, th * 0.8f);
        }
        break;
    case TI_Soft:
        for (int i = 4; i >= 1; i--) dl->AddCircleFilled(c, s * 0.1f * i, i == 1 ? yellow : i == 2 ? orange : i == 3 ? IM_COL32(220, 80, 40, 255) : IM_COL32(110, 40, 160, 255), 24);
        break;
    case TI_QuadDraw:
        icQuad(dl, P(0.15f, 0.2f), P(0.65f, 0.15f), P(0.75f, 0.7f), P(0.2f, 0.75f), IM_COL32(90, 230, 120, 70), green);
        for (ImVec2 q : { P(0.15f, 0.2f), P(0.65f, 0.15f), P(0.75f, 0.7f), P(0.2f, 0.75f) }) dl->AddCircleFilled(q, s * 0.06f, green);
        dl->AddLine(P(0.62f, 0.62f), P(0.92f, 0.92f), white, th); dl->AddTriangleFilled(P(0.56f, 0.56f), P(0.66f, 0.6f), P(0.6f, 0.66f), white); break;
    case TI_Grow: faceQ(icMix(orange, 0.9f)); icArrow(dl, c, P(0.95f, 0.1f), white, th * 0.8f); icArrow(dl, c, P(0.05f, 0.92f), white, th * 0.8f); break;
    case TI_Shrink: faceQ(icMix(orange, 0.9f)); icArrow(dl, P(0.95f, 0.1f), P(0.62f, 0.38f), white, th * 0.8f); icArrow(dl, P(0.05f, 0.92f), P(0.38f, 0.64f), white, th * 0.8f); break;
    case TI_SelectAll:
        for (int y = 0; y < 2; y++) for (int x = 0; x < 2; x++) icQuad(dl, P(0.12f + x * 0.4f, 0.12f + y * 0.4f), P(0.48f + x * 0.4f, 0.12f + y * 0.4f), P(0.48f + x * 0.4f, 0.48f + y * 0.4f), P(0.12f + x * 0.4f, 0.48f + y * 0.4f), icMix(orange, 0.9f), dark);
        break;
    case TI_Cube: icCube(dl, c, s * 0.72f, blue); break;
    case TI_Sphere: icSphere(dl, c, s * 0.36f, blue); break;
    case TI_Cylinder: icCylinder(dl, c, s * 0.9f, blue); break;
    case TI_Plane: icQuad(dl, P(0.08f, 0.6f), P(0.5f, 0.4f), P(0.92f, 0.6f), P(0.5f, 0.8f), icMix(blue, 1.1f), dark); break;
    case TI_Cone: {
        ImVec2 tri[3] = { P(0.5f, 0.12f), P(0.16f, 0.76f), P(0.84f, 0.76f) };
        dl->AddTriangleFilled(tri[0], tri[1], P(0.5f, 0.82f), blue); dl->AddTriangleFilled(tri[0], P(0.5f, 0.82f), tri[2], icMix(blue, 0.6f));
        dl->AddEllipse(P(0.5f, 0.76f), ImVec2(s * 0.34f, s * 0.08f), dark, 0, 0, 1.2f); break;
    }
    case TI_Torus:
        dl->AddEllipse(c, ImVec2(s * 0.38f, s * 0.24f), blue, 0, 32, s * 0.14f);
        dl->AddEllipse(ImVec2(c.x, c.y - s * 0.03f), ImVec2(s * 0.38f, s * 0.24f), icMix(blue, 1.4f), 0, 32, s * 0.04f); break;
    case TI_PlanarX: case TI_PlanarY: case TI_PlanarZ: {
        icCube(dl, ImVec2(c.x + s * 0.08f, c.y + s * 0.06f), s * 0.56f, grey);
        const ImU32 ac = id == TI_PlanarX ? red : id == TI_PlanarY ? green : blue;
        icArrow(dl, P(0.06f, 0.14f), P(0.36f, 0.4f), ac, th);
        icText(dl, P(0.2f, 0.12f), s * 0.36f, ac, id == TI_PlanarX ? "X" : id == TI_PlanarY ? "Y" : "Z"); break;
    }
    case TI_CylMap: icCylinder(dl, c, s * 0.8f, grey); dl->AddEllipse(c, ImVec2(s * 0.44f, s * 0.15f), yellow, 0, 24, th * 0.7f); break;
    case TI_SphMap: icSphere(dl, c, s * 0.3f, grey); dl->AddEllipse(c, ImVec2(s * 0.42f, s * 0.42f), yellow, 0, 24, th * 0.6f); break;
    case TI_AutoMap: icCube(dl, c, s * 0.56f, grey); icArrow(dl, P(0.5f, 0.0f), P(0.5f, 0.16f), yellow, th * 0.7f); icArrow(dl, P(0.0f, 0.6f), P(0.16f, 0.6f), yellow, th * 0.7f); icArrow(dl, P(1.0f, 0.6f), P(0.84f, 0.6f), yellow, th * 0.7f); break;
    case TI_Layout:
        dl->AddRect(P(0.08f, 0.08f), P(0.92f, 0.92f), grey, 0, 0, 1.2f);
        dl->AddRectFilled(P(0.14f, 0.14f), P(0.52f, 0.5f), icMix(blue, 0.9f)); dl->AddRectFilled(P(0.58f, 0.14f), P(0.86f, 0.38f), icMix(green, 0.9f));
        dl->AddRectFilled(P(0.58f, 0.44f), P(0.86f, 0.86f), icMix(orange, 0.9f)); dl->AddRectFilled(P(0.14f, 0.56f), P(0.52f, 0.86f), icMix(purple, 0.9f)); break;
    case TI_Normalize:
        dl->AddRect(P(0.1f, 0.1f), P(0.9f, 0.9f), grey, 0, 0, 1.2f);
        dl->AddRectFilled(P(0.38f, 0.38f), P(0.62f, 0.62f), blue);
        icArrow(dl, P(0.62f, 0.62f), P(0.88f, 0.88f), yellow, th * 0.8f); icArrow(dl, P(0.38f, 0.38f), P(0.12f, 0.12f), yellow, th * 0.8f); break;
    case TI_Rot90:
        dl->PathArcTo(c, s * 0.32f, -1.5708f, 3.14159f, 20); dl->PathStroke(green, 0, th);
        dl->AddTriangleFilled(P(0.5f, 0.06f), P(0.5f, 0.32f), P(0.34f, 0.18f), green); break;
    case TI_FlipU:
        dl->AddLine(P(0.5f, 0.08f), P(0.5f, 0.92f), grey, 1.2f);
        dl->AddTriangleFilled(P(0.44f, 0.25f), P(0.44f, 0.75f), P(0.1f, 0.5f), blue); dl->AddTriangle(P(0.56f, 0.25f), P(0.56f, 0.75f), P(0.9f, 0.5f), blue, 1.5f); break;
    case TI_FlipV:
        dl->AddLine(P(0.08f, 0.5f), P(0.92f, 0.5f), grey, 1.2f);
        dl->AddTriangleFilled(P(0.25f, 0.44f), P(0.75f, 0.44f), P(0.5f, 0.1f), green); dl->AddTriangle(P(0.25f, 0.56f), P(0.75f, 0.56f), P(0.5f, 0.9f), green, 1.5f); break;
    case TI_Shell: {
        ImVec2 b[6] = { P(0.2f, 0.25f), P(0.55f, 0.12f), P(0.85f, 0.35f), P(0.78f, 0.78f), P(0.4f, 0.88f), P(0.14f, 0.6f) };
        dl->AddConvexPolyFilled(b, 6, icMix(blue, 0.8f)); dl->AddPolyline(b, 6, orange, ImDrawFlags_Closed, th); break;
    }
    case TI_Sew:
        icQuad(dl, P(0.06f, 0.2f), P(0.46f, 0.2f), P(0.46f, 0.8f), P(0.06f, 0.8f), icMix(blue, 0.8f), dark);
        icQuad(dl, P(0.54f, 0.2f), P(0.94f, 0.2f), P(0.94f, 0.8f), P(0.54f, 0.8f), icMix(blue, 0.8f), dark);
        for (int i = 0; i < 4; i++) dl->AddLine(P(0.4f, 0.26f + i * 0.16f), P(0.6f, 0.34f + i * 0.16f), yellow, th * 0.7f); break;
    case TI_Unfold:
        icQuad(dl, P(0.1f, 0.3f), P(0.45f, 0.2f), P(0.45f, 0.8f), P(0.1f, 0.7f), icMix(blue, 0.7f), dark);
        icQuad(dl, P(0.45f, 0.2f), P(0.9f, 0.2f), P(0.9f, 0.8f), P(0.45f, 0.8f), icMix(blue, 1.0f), dark);
        icArrow(dl, P(0.2f, 0.5f), P(0.02f, 0.5f), yellow, th * 0.8f); break;
    case TI_Texel:
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) dl->AddRectFilled(P(0.1f + x * 0.2f, 0.1f + y * 0.2f), P(0.3f + x * 0.2f, 0.3f + y * 0.2f), ((x + y) & 1) ? IM_COL32(60, 60, 70, 255) : IM_COL32(200, 200, 210, 255));
        icText(dl, c, s * 0.4f, orange, "px"); break;
    case TI_Checker:
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) dl->AddRectFilled(P(0.1f + x * 0.2f, 0.1f + y * 0.2f), P(0.3f + x * 0.2f, 0.3f + y * 0.2f), ((x + y) & 1) ? IM_COL32(230, 120, 90, 255) : IM_COL32(240, 220, 140, 255));
        break;
    case TI_Udim:
        for (int x = 0; x < 3; x++) dl->AddRect(P(0.06f + x * 0.3f, 0.3f), P(0.34f + x * 0.3f, 0.7f), x == 0 ? orange : grey, 0, 0, 1.3f);
        icText(dl, P(0.2f, 0.5f), s * 0.24f, white, "1001"); break;
    case TI_Brush:
        dl->AddLine(P(0.85f, 0.12f), P(0.45f, 0.55f), IM_COL32(190, 140, 90, 255), th * 1.6f);
        dl->AddTriangleFilled(P(0.42f, 0.5f), P(0.52f, 0.6f), P(0.15f, 0.88f), orange);
        dl->AddCircleFilled(P(0.2f, 0.82f), s * 0.08f, red); break;
    case TI_Eraser:
        icQuad(dl, P(0.2f, 0.55f), P(0.55f, 0.2f), P(0.85f, 0.5f), P(0.5f, 0.85f), IM_COL32(240, 150, 170, 255), dark);
        icQuad(dl, P(0.2f, 0.55f), P(0.35f, 0.4f), P(0.65f, 0.7f), P(0.5f, 0.85f), white, dark); break;
    case TI_Smudge: dl->AddCircleFilled(P(0.35f, 0.55f), s * 0.2f, IM_COL32(120, 180, 255, 160)); dl->AddCircleFilled(P(0.6f, 0.45f), s * 0.2f, IM_COL32(255, 140, 120, 160)); break;
    case TI_Projection: icCube(dl, P(0.62f, 0.6f), s * 0.5f, grey); dl->AddRect(P(0.06f, 0.08f), P(0.42f, 0.4f), yellow, 0, 0, th * 0.7f); icArrow(dl, P(0.3f, 0.36f), P(0.52f, 0.52f), yellow, th * 0.7f); break;
    case TI_UVEditor:
        dl->AddRect(P(0.08f, 0.08f), P(0.92f, 0.92f), grey, 0, 0, 1.2f);
        icQuad(dl, P(0.2f, 0.3f), P(0.5f, 0.2f), P(0.6f, 0.6f), P(0.25f, 0.7f), IM_COL32(80, 150, 240, 120), blue);
        icText(dl, P(0.74f, 0.78f), s * 0.3f, white, "UV"); break;
    case TI_Frame:
        for (int k = 0; k < 4; k++) { float x = k & 1 ? 0.9f : 0.1f, y = k & 2 ? 0.9f : 0.1f; dl->AddLine(P(x, y), P(x + (k & 1 ? -0.25f : 0.25f), y), white, th); dl->AddLine(P(x, y), P(x, y + (k & 2 ? -0.25f : 0.25f)), white, th); }
        dl->AddCircleFilled(c, s * 0.12f, orange); break;
    case TI_Snap:
        dl->PathArcTo(P(0.5f, 0.45f), s * 0.28f, 3.14159f, 6.2832f, 16); dl->PathStroke(red, 0, s * 0.16f);
        dl->AddRectFilled(P(0.16f, 0.45f), P(0.3f, 0.78f), red); dl->AddRectFilled(P(0.7f, 0.45f), P(0.84f, 0.78f), red);
        dl->AddRectFilled(P(0.16f, 0.66f), P(0.3f, 0.8f), white); dl->AddRectFilled(P(0.7f, 0.66f), P(0.84f, 0.8f), white); break;
    case TI_Paint3D: icSphere(dl, P(0.4f, 0.6f), s * 0.3f, grey); dl->AddCircleFilled(P(0.36f, 0.56f), s * 0.12f, red); dl->AddLine(P(0.9f, 0.1f), P(0.55f, 0.45f), IM_COL32(190, 140, 90, 255), th * 1.4f); break;
    default: dl->AddRect(P(0.15f, 0.15f), P(0.85f, 0.85f), grey); break;
    }
}
// A square icon button (with an optional label under it: Blender-style tool boxes). Returns true on click.
static bool iconTile(const char* id, int icon, const char* label, const char* tip, bool active = false, float size = 0.0f, bool enabled = true) {
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    if (size <= 0) size = 30.0f * dpi;
    const float labelH = label ? ImGui::GetFontSize() * 0.95f : 0.0f;
    float w = size;
    if (label) w = std::max(size, ImGui::CalcTextSize(label).x * 0.86f + 6 * dpi);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(id);
    ImGui::BeginDisabled(!enabled);
    const bool clicked = ImGui::InvisibleButton("##t", ImVec2(w, size + labelH));
    const bool hov = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    ImGui::EndDisabled();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 bg = active ? IM_COL32(60, 110, 190, 255) : hov ? IM_COL32(70, 74, 86, 255) : IM_COL32(48, 51, 60, 255);
    dl->AddRectFilledMultiColor(p, ImVec2(p.x + w, p.y + size + labelH), icMix(bg, 1.18f), icMix(bg, 1.18f), icMix(bg, 0.82f), icMix(bg, 0.82f));
    dl->AddRect(p, ImVec2(p.x + w, p.y + size + labelH), active ? IM_COL32(130, 180, 255, 255) : IM_COL32(25, 27, 32, 255), 4.0f * dpi, 0, 1.0f);
    const float is = size * 0.78f;
    if (!enabled) dl->PushClipRect(p, ImVec2(p.x + w, p.y + size + labelH), true);
    drawToolIcon(dl, icon, ImVec2(p.x + (w - is) * 0.5f, p.y + (size - is) * 0.5f), is);
    if (!enabled) { dl->AddRectFilled(p, ImVec2(p.x + w, p.y + size + labelH), IM_COL32(30, 32, 38, 150)); dl->PopClipRect(); }
    if (label) {
        ImFont* f = ImGui::GetFont();
        const float fs = ImGui::GetFontSize() * 0.86f;
        ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, label);
        dl->AddText(f, fs, ImVec2(p.x + (w - ts.x) * 0.5f, p.y + size - 1 * dpi), enabled ? IM_COL32(225, 228, 235, 255) : IM_COL32(130, 132, 140, 255), label);
    }
    if (hov && tip && tip[0]) ImGui::SetTooltip("%s", tip);
    ImGui::PopID();
    return clicked && enabled;
}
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
static float tileWidth(const char* label, float size = 0.0f) {
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    if (size <= 0) size = 30.0f * dpi;
    return label ? std::max(size, ImGui::CalcTextSize(label).x * 0.86f + 6 * dpi) : size;
}
