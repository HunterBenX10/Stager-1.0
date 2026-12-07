#pragma once
// Polygon modeling session: component selection, tools and texture painting.

// Modeling, Quad Draw, UV Editor and texture painting.
// One mesh is "in edit" at a time (g_ms): its polygons live in g_ms.em and the render mesh is
// rebuilt from them after each change. Component modes like Maya: F8 object, F9 vertex, F10 edge,
// F11 face; right-click for the modes and tools.
struct ModelSession {
    int mesh = -1;
    mdl::EditMesh em;
    int mode = 0;                       // 0 object, 1 vertex, 2 edge, 3 face
    std::set<int> selP, selF;
    std::set<uint64_t> selE;
    // soft select (B)
    bool soft = false; float softRadius = 0.25f; int falloff = 0;   // 0 smooth, 1 linear, 2 sharp
    // transform tool settings (Maya: tool settings of move / rotate / scale)
    int axis = 0;                       // 0 world, 1 object, 2 normal (component)
    bool stepSnap = false; float stepMove = 0.1f, stepRotate = 15.0f, stepScale = 0.1f;
    // tool options
    float extrudeOffset = 0.05f; bool keepTogether = true;
    int bridgeDivisions = 0; float mergeDistance = 0.001f; int relaxIterations = 3;
    int tool = 0;                       // 0 select / move, 1 insert edge loop, 2 quad draw, 3 texture paint
    // gizmo drag
    bool dragging = false; Mat4 g0; std::vector<int> dragPts; std::vector<Vec3> dragStart; std::vector<float> dragW;
    Mat4 gizmo = Mat4::identity();
    // box select
    bool box = false; ImVec2 boxStart;
    // quad draw: the surface to draw on, and loose dots (world)
    int live = -1; std::vector<Vec3> dots; int dragDot = -1, dragPoint = -1;
    // insert edge loop hover
    uint64_t hoverEdge = 0; float hoverT = 0.5f; bool hoverValid = false;
    // UV editor selection: corners (face, corner)
    std::set<std::pair<int, int>> uvSel;
};
inline ModelSession g_ms;
// Texture painting
struct TexPaint {
    float color[3] = { 0.85f, 0.25f, 0.2f };
    float radius = 0.05f;              // world metres (viewport) / fraction of the texture (UV view)
    float strength = 0.8f, hardness = 0.5f;
    int size = 1024;                    // a new painted texture's size
    bool stroke = false; int texture = -1;   // the texture being painted this stroke
    int lastMat = -1;
    std::string msg;
    int brush = 0;
    std::map<int, std::vector<uint8_t>> base;   // per texture: the pixels before any painting (what Erase brings back)
    // projection stencil: an image laid over the viewport; the brush paints its colours onto the surface under it
    std::vector<uint8_t> stencil; int stW = 0, stH = 0; ID3D11ShaderResourceView* stencilSRV = nullptr; std::string stencilName;
    float stencilOpacity = 0.45f, stencilScale = 0.8f, stencilX = 0.5f, stencilY = 0.5f;
    Mat4 vp = Mat4::identity(); float vpW = 1, vpH = 1; Vec3 camPos; bool camOrtho = false; Vec3 camFwd;   // the view, for projection
};
inline TexPaint g_tp;
inline const char* kBrushNames[] = { "Paint", "Erase", "Blur", "Projection" };
inline const int kBrushIcons[] = { TI_Brush, TI_Eraser, TI_Smudge, TI_Projection };
// Applies a dab's coverage with the current brush. pos (world) is only needed by Projection.
struct DabTexel { float f; Vec3 p; };

bool msOn();
float modelHardAngle(int mi);
bool modelingActive();
void msWorld(App& app, std::vector<Vec3>& P, std::vector<Mat4>* outS = nullptr);
void msApply(App& app, bool full = true);
bool msBegin(App& app, int mi, int mode);
void msEnd();
void setModelMode(App& app, int mode);
void geometryRestored(App& app, int mi);
std::set<int> msSelPoints();
std::set<int> msSelFacesOrAll();
void msOp(App& app, const char* label, const std::function<bool()>& fn);
void msExtrude(App& app);
void msBridge(App& app);
void msDelete(App& app);
void msMerge(App& app, bool center);
void msSelectAll();
void msGrow(bool grow);
int paintTextureFor(App& app, int mat);
void pushTexUndo(App& app, int tex);
void paintDabUV(App& app, int tex, float u, float v, float radius);
void paintStrokeEnd(App& app);
bool modelViewport(App& app, ImDrawList* dl, ImVec2 origin, const CameraView& cam, bool hovered);
void modelingMenuItems(App& app);
bool modelingKeys(App& app);
inline bool texturePainting() { return g_ms.tool == 3; }
