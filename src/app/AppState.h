#pragma once
// The application state: App and the data it owns.

// App state
struct OrbitCamera {
    Vec3 target{ 0, 1, 0 };
    float yaw = 20, pitch = 10;     // degrees
    float distance = 5;
    float focalLength = 50;         // mm, 35mm full-frame
};
struct ExportJob {
    bool active = false;
    bool single = false;   // a still: written as exactly <name>.png (what the Save As picked)
    int index = 0, count = 0;
    int startFrame = 0;
    std::string folder, baseName;
    std::chrono::steady_clock::time_point started;
    bool writePng = true;
    std::unique_ptr<VideoWriter> video;   // MP4 output (Media Foundation), null = PNG only
    std::string videoPath;
    std::string lastOutput;
    int loops = 1;                                // the video plays the range this many times (walk cycles)
    std::vector<std::vector<uint8_t>> cache;      // the frames of the first pass, reused for the repeats
    bool useCache = false;
    // ray traced frames build up over several app frames (the window stays responsive): samples so far
    int rtDone = 0, rtTarget = 0;
    bool rtFrame = false;                         // a frame is in progress (posed, simulated)
    int rtChunk = 1;                              // samples per app frame, adapted to keep ~20 fps
    // the camera the render looks through, fixed when it starts (the viewport stays free meanwhile)
    int camUser = -1, camFile = -1;               // a saved camera / a camera from the file (-1: neither)
    bool camCuts = false;                         // follow the timeline's camera cuts
    bool camOrbitKeyed = false;                   // the perspective camera is animated (its keys drive it)
    OrbitCamera camOrbit;                         // the perspective view as it was
    bool camOrtho = false;
    double stillTime = 0;
    std::chrono::steady_clock::time_point rtLast;
    int total() const { return count * std::max(1, loops); }
};
struct App {
    HWND hwnd = nullptr;
    Scene scene;
    Renderer renderer;
    RenderTarget viewportRT, exportRT;
    RenderSettings settings;
    OrbitCamera orbit;
    int activeCamera = -1;          // -1 = orbit camera, otherwise index into scene.cameras

    // timeline
    double time = 0;
    bool playing = false;
    bool loop = true;
    float speed = 1.0f;
    bool turntable = false;
    float turntableSpeed = 30.0f;   // degrees per second
    float turntableAngle = 0.0f;
    float poseAngle = 0.0f;
    std::vector<Mat4> prevNodeWorld;
    Vec3 turntablePivot;
    // where the suns' handles circle: the stage as it was when the scene opened, so they stay put when
    // the character moves (unless the lights follow it)
    mutable Vec3 sunAnchor; mutable float sunAnchorR = 0; mutable bool sunAnchorSet = false;

    std::vector<Mat4> nodeWorld;
    Vec3 boundsMin, boundsMax;
    // Lighting / shadows use a steady box: every pose of the clip so far (grows, never shrinks),
    // reset when the clip, the meshes or a character's placement change - so the shadow camera
    // and light handles don't jitter with the animation.
    Vec3 stageMin = Vec3(1e30f, 1e30f, 1e30f), stageMax = Vec3(-1e30f, -1e30f, -1e30f);
    uint64_t stageKey = 0;

    // viewport
    int viewportW = 1280, viewportH = 720;
    bool matchRenderAspect = false;
    bool powerSaver = true;
    bool gpuChanged = false;        // shows "restart to apply"

    // panels (closable, reopen from View > Panels)
    bool showScene = true, showLook = true, showMaterials = true, showExport = true, showTimeline = true;

    // export settings
    int exportW = 1920, exportH = 1080;
    int exportStart = 0, exportEnd = 0;
    bool exportHQ = false;
    int outputFormat = 0;           // 0 MP4 video, 1 PNG frames, 2 both
    bool exportTurntable = false;
    bool exportSeamless = false;   // off by default: turn it on for cycles
    bool smoothPlayback = false;
    char exportFolder[512] = "";
    char exportName[128] = "shot";
    bool exportAsk = true;
    int videoQuality = 1;           // MP4 bitrate: 0 standard, 1 high, 2 maximum
    int exportLoops = 1;            // repeat the range in the video (a walk cycle x 4)
    int renderCam = -1;             // Render camera: -1 the current view, 0.. a saved camera, 1000 + i a camera from the file
    ExportJob job;

    std::string message;            // shown in a popup
    bool resetLayout = false;

    // physics (spring joints + cloth)
    Physics physics;
    bool timeJumped = true;         // scrub / clip change: snap the simulation to the pose
    bool showPhysics = true;
    bool showSequencer = true;
    bool showGraph = true;             // Graph Editor (under the timeline by default)
    bool showModeling = false;         // Modeling Toolkit
    bool showUV = false;               // UV Editor
    bool showSceneSetup = false;       // Scene setup: what each object is, lights / cameras from the file
    bool showRigging = false;          // Rigging Toolkit
    bool showScript = false;           // Script Editor (Python, Stager commands, session history)
    CurveSet curves;                   // keyed attributes (camera, lights, objects)
    bool autoKey = false;              // changing a keyed value keys it at the current frame
    char springKeywordsEdit[256] = "";

    // objects: the whole character, each mesh, and snapshots
    Mat4 modelXform = Mat4::identity();
    // The heavy part of a snapshot is shared (never copied), so undo history stays tiny.
    struct SnapData {
        std::vector<Mat4> world;                    // posed node matrices (after physics)
        std::vector<std::vector<Vertex>> cloth;     // per mesh simulated vertices (empty = none)
    };
    struct Snapshot {
        std::string name;
        std::shared_ptr<const SnapData> data;
        Mat4 root = Mat4::identity();               // moved with the gizmo
        Vec3 center, bmin, bmax;                    // at capture time
        bool visible = true;
    };
    std::vector<Snapshot> snapshots;
    // Collision objects you add (Add > Collider). Cloth and hair bump into them live.
    struct Collider {
        std::string name;
        int shape = 0;                  // 0 sphere, 1 capsule
        Mat4 xform = Mat4::identity();  // position / rotation / scale (gizmo)
        float radius = 0.25f;
        float halfLength = 0.3f;        // capsule: half the distance between the two end centres
        int linkedMesh = -1;            // >= 0: follows that mesh (e.g. the demo ball)
        Vec3 localCenter;               // centre in the linked mesh's space
        bool enabled = true;
    };
    std::vector<Collider> colliders;
    // Saved camera views (Add > Camera from view). "Look through" jumps the orbit camera there.
    struct UserCamera { std::string name; OrbitCamera orbit; };
    std::vector<UserCamera> userCameras;
    std::string studioLightNames[3];
    std::string skyName;            // the sky's name in the scene list (empty: "Sky")   // renamed key / fill / rim (empty: the default name)
    // Shot cameras: the viewport looks through the perspective camera (perspOrbit, the "cam" channels) or a
    // saved camera (userCameras[viewCam], its own keyable "ucam:i" channels). app.orbit is the working copy.
    OrbitCamera perspOrbit;
    int viewCam = -1;
    // Camera cuts (Unreal's Camera Cuts track): from `frame` on, look through `cam` (-1 perspective,
    // 0.. saved cameras, 1000 + k the file's cameras)
    struct Cut { int frame = 0; int cam = -1; };
    std::vector<Cut> cuts;
    bool useCuts = true;
    bool grabbing = false;          // Ctrl+drag on cloth / hair

    enum SelKind { SelNone, SelCharacter, SelMesh, SelSnapshot, SelCollider, SelLight, SelStudioLight, SelCamera, SelClip, SelGroup, SelExtra };
    // Outliner groups (folders): items of one kind, moved and edited together.
    enum GroupKind { GroupMeshes, GroupLights, GroupColliders, GroupSnapshots, GroupCameras };
    struct Group { std::string name; int kind = GroupMeshes; std::vector<int> members; bool open = true; Vec3 pivotOffset = Vec3(0, 0, 0); };   // pivot: from the members' middle
    std::vector<Group> groups;
    Mat4 groupXform = Mat4::identity();   // gizmo proxy for the selected group
    std::vector<int> multi;               // Ctrl+click selection (same kind) for grouping
    int multiKind = -1;
    SelKind selKind = SelNone;
    int selIndex = -1;
    int gizmoOp = 0;                // 0 move, 1 rotate, 2 scale, 3 select only (no gizmo)
    bool gizmoLocal = true;   // Object axes: a control turns about its own axes
    float gizmoSize = 0.11f;        // ImGuizmo size in clip space (+ / - keys)
    bool pivotMode = false;         // edit the pivot instead of the object (toggle, or hold D)
    bool snapGrid = false;          // hold X
    bool snapVertex = false;        // hold V
    float snapStep = 0.1f;          // grid snap (m), rotation snaps to 15 degrees
    Mat4 lightXform = Mat4::identity();   // gizmo proxy for the selected light
    int selMaterial = -1;           // material being edited in the Materials panel
    std::vector<RenderTarget> thumbs;     // material balls
    std::vector<uint64_t> thumbKeys;
    std::string envPath;            // HDRI file
    bool showVisuals = true;
    bool showCamera = true;
    bool viewChannels[3] = { true, true, true };   // R / G / B shown in the viewport (viewport only)
    bool rtWarned = false;          // the ray tracing warning was shown
    bool jointsInRenders = false;

    // turnaround sheet
    int turnViews = 4;              // 3, 4, 5 or 8 views
    bool turnOrtho = true;
    float turnTileAspect = 0.55f;   // tile width / height

    // Undo / redo: tiny byte snapshots of the editable state (see "Undo" below).
    // A mesh's geometry (modeling, UV edits, painted colour sets): kept in an undo step of its own
    struct MeshGeo {
        std::vector<Vertex> vertices; std::vector<uint32_t> indices; std::vector<MeshPart> parts;
        std::vector<uint32_t> faceSizes, faceVerts, faceFirstTri, wireIndices, baseWireIndices, controlPoint;
        std::vector<std::string> colorSetNames; std::vector<float> colors;
        Vec3 localMin, localMax, pivot;
        int subdivApplied = 0;
        std::vector<Vertex> baseVertices; std::vector<uint32_t> baseIndices; std::vector<MeshPart> baseParts; std::vector<float> baseColors; std::vector<uint32_t> baseControlPoint;
    };
    struct UndoEntry {
        std::vector<uint8_t> blob; std::vector<std::shared_ptr<const SnapData>> refs;
        int geoMesh = -1; std::shared_ptr<MeshGeo> geo;
        int texIndex = -1; std::shared_ptr<std::vector<uint8_t>> texPixels;
        std::string label;
    };
    std::vector<UndoEntry> undoStack, redoStack;
    UndoEntry undoCurrent;
    bool undoValid = false;
    // Unsaved changes: the editable state when the stage was last opened / saved (compared on close / New / Open)
    std::vector<uint8_t> savedBlob;
    bool cleanPending = true;
    bool geoDirty = false;          // modeling / texture paint since then (not in the state blob)
    std::string toast;              // short status message (undo / redo)
    double toastUntil = 0;

    // Navigation gizmo: animated snap to a view
    bool camAnim = false;
    // Camera shake (keyable "Shake" channel on the camera): handheld noise on the view, deterministic per frame
    float camShake = 0.0f;          // 0 none, 1 = full Amount
    float shakeAmount = 1.5f;       // degrees at Shake 1
    float shakeSpeed = 7.0f;        // wobbles per second
    float shakeRough = 0.5f;        // 0 smooth sway, 1 jittery
    float shakeRoll = 0.5f;         // how much it rolls (tilts the horizon), times Amount
    float shakeMove = 0.0f;         // cm of position jolt at Shake 1
    int shakeHitFrames = 12;        // a hit dies away over this many frames
    double shakeTime = 0;           // the time the pose was computed for (exports too)
    // Simulation cache: each frame's cloth / hair state, so playback replays instead of simulating.
    struct SimCache {
        uint64_t key = 0;
        std::map<int, Physics::State> frames;
        size_t bytes = 0;
        bool chain = false;   // the live simulation has run unbroken from a cached / first frame
        int loaded = -1;      // frame whose cached state is in the simulation right now
    } simCache;
    struct Bake { bool active = false; int frame = 0, first = 0, last = 0; double savedTime = 0; bool savedPlaying = false; } bake;
    float physicsMs = 0;          // smoothed time the simulation takes per frame
    bool orthoView = false;      // orthographic orbit camera
    int orthoAxis = -1;
    float animT = 0, animFromYaw = 0, animFromPitch = 0, animToYaw = 0, animToPitch = 0;

    bool showStartCard = true;
    std::string retargetReport;     // result of the last "Import animation"
    bool gizmoHot = false;          // mouse over / dragging the gizmo last frame

    // Edit > Preferences (saved in stager_settings.ini)
    float orbitSpeed = 1.0f, zoomSpeed = 1.0f;
    float rotSnap = 15.0f;          // degrees per step when snapping rotation
    bool snapAbsolute = false;
    bool showVerts = false, showEdges = false, showFaces = false;   // component display on the selected mesh
    bool cameraLocked = false;      // the view camera can't be orbited / panned / zoomed / framed
    bool showIcons = true;          // light / camera / collider icons in the viewport
    int playStart = -1, playEnd = -1;   // playback range in frames (-1 = the clip's own start / end)
    int animEnd = 120;      // the timeline runs at least this far (frames) - Maya's animation end; typing a later playback end stretches it
    double flashTime = -10;
    struct Paint { bool active = false; int target = 0; int mesh = -1; float value = 1.0f, radius = 0.06f, strength = 0.5f; bool stroke = false, physicsWas = true, smearDirty = false;
                   int joint = 0; int op = 0; bool skinDirty = false; } paint;
    float uiScale = 1.0f;           // interface size
    int cacheMB = 768;              // most memory the simulation cache may use
    bool showPrefs = false;
    int frameLimit = 0;             // 0 vsync (monitor rate), 1 unlimited
    std::string scenePath;          // the .stager file open now ("" = not saved yet)
};
inline ID3D11ShaderResourceView* g_logo = nullptr;   // the Stager logo for the menu bar / About
inline bool g_showAbout = false;
inline ImFont* g_fontBold = nullptr;
inline ImFont* g_fontTitle = nullptr;   // Poppins ExtraBold, for the splash banner
inline bool g_icons = false;                         // Segoe MDL2 / Fluent icons available
inline bool g_pickFocus = false;                      // the next viewport click sets the focus distance
inline float g_pickDistance = 1e30f;                 // ray distance of the last pick() hit
inline size_t g_pickIndex = 0;                       // first index of the triangle hit (finds the material slot)
inline ID3D11ShaderResourceView* g_iconTex = nullptr; // toolbar / outliner icon atlas

void writePrefs(FILE* f);
void applyPrefs(App& a);
