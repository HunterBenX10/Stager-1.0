// Viewport camera: lens, framing and the per-frame camera build.
#include "StagerApp.h"

static CameraView buildCameraBase(App& app, float aspect);

// Camera
float fovFromFocal(float mm) { return 2.0f * std::atan(24.0f / (2.0f * mm)); }

// Smooth noise, -1..1: value noise with a cubic blend (same value for the same t every time)
static float shakeNoise(double t, int seed) {
    const double fl = std::floor(t);
    auto h = [&](long long i) { uint32_t x = (uint32_t)(i * 2654435761u) ^ (uint32_t)(seed * 40503u + 0x9e3779b9u); x ^= x >> 15; x *= 0x2c1b3c6du; x ^= x >> 12; x *= 0x297a2d39u; x ^= x >> 15; return (x & 0xFFFFFF) / 8388607.5f - 1.0f; };
    const float f = (float)(t - fl), u = f * f * (3 - 2 * f);
    return h((long long)fl) * (1 - u) + h((long long)fl + 1) * u;
}

CameraView buildCamera(App& app, float aspect) {
    CameraView cv = buildCameraBase(app, aspect);
    const float k = app.camShake;
    if (std::fabs(k) < 1e-4f || app.shakeAmount <= 0) return cv;
    const double t = app.shakeTime * app.shakeSpeed;
    auto n = [&](int ch) { return shakeNoise(t, ch) + app.shakeRough * 0.5f * shakeNoise(t * 2.7 + 13.1, ch + 7) + app.shakeRough * 0.25f * shakeNoise(t * 6.1 + 5.3, ch + 17); };
    const float d2r = kPi / 180.0f;
    const float ax = n(1) * app.shakeAmount * k * d2r, ay = n(2) * app.shakeAmount * k * d2r, az = n(3) * app.shakeAmount * app.shakeRoll * k * d2r;
    Mat4 rx = Mat4::identity(), ry = Mat4::identity(), rz = Mat4::identity();
    rx.m[1][1] = std::cos(ax); rx.m[1][2] = -std::sin(ax); rx.m[2][1] = std::sin(ax); rx.m[2][2] = std::cos(ax);
    ry.m[0][0] = std::cos(ay); ry.m[0][2] = std::sin(ay); ry.m[2][0] = -std::sin(ay); ry.m[2][2] = std::cos(ay);
    rz.m[0][0] = std::cos(az); rz.m[0][1] = -std::sin(az); rz.m[1][0] = std::sin(az); rz.m[1][1] = std::cos(az);
    Mat4 jolt = Mat4::identity();
    const float mv = app.shakeMove * 0.01f * k;
    jolt.m[0][3] = n(4) * mv; jolt.m[1][3] = n(5) * mv; jolt.m[2][3] = n(6) * mv * 0.5f;
    cv.view = jolt * rz * rx * ry * cv.view;
    return cv;
}

static CameraView buildCameraBase(App& app, float aspect) {
    CameraView cv;
    Vec3 c = (app.boundsMin + app.boundsMax) * 0.5f;
    float radius = std::max(1e-3f, length(app.boundsMax - app.boundsMin) * 0.5f);

    if (app.activeCamera >= 0 && app.activeCamera < (int)app.scene.cameras.size()) {
        const CameraInfo& ci = app.scene.cameras[app.activeCamera];
        const Mat4& w = app.nodeWorld[ci.node];
        // Remove any scale (unit conversion) from the camera transform.
        Vec3 right = normalize(Vec3(w.m[0][0], w.m[1][0], w.m[2][0]));
        Vec3 up = normalize(Vec3(w.m[0][1], w.m[1][1], w.m[2][1]));
        Vec3 back = normalize(Vec3(w.m[0][2], w.m[1][2], w.m[2][2]));
        Vec3 pos = w.translation();
        Mat4 v = Mat4::identity();
        v.m[0][0] = right.x; v.m[0][1] = right.y; v.m[0][2] = right.z; v.m[0][3] = -dot(right, pos);
        v.m[1][0] = up.x;    v.m[1][1] = up.y;    v.m[1][2] = up.z;    v.m[1][3] = -dot(up, pos);
        v.m[2][0] = back.x;  v.m[2][1] = back.y;  v.m[2][2] = back.z;  v.m[2][3] = -dot(back, pos);
        cv.view = v;
        cv.position = pos;
        cv.fovY = ci.fovYDegrees * kPi / 180.0f;
        cv.yawDegrees = std::atan2(back.x, back.z) * 180.0f / kPi;
        float dist = length(pos - c);
        float zn = std::max(radius * 0.002f, (dist - radius * 3.0f) * 0.5f);
        cv.proj = perspectiveRH(cv.fovY, aspect, std::max(zn, 1e-4f), dist + radius * 20.0f);
        return cv;
    }

    OrbitCamera& o = app.orbit;
    float yaw = o.yaw * kPi / 180.0f, pitch = o.pitch * kPi / 180.0f;
    Vec3 dir(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw));
    // Straight up / down: keep "up" on screen pointing along the view's yaw
    Vec3 up(0, 1, 0);
    if (std::fabs(o.pitch) > 89.5f) up = Vec3(std::sin(yaw), 0, std::cos(yaw)) * (o.pitch > 0 ? -1.0f : 1.0f);
    cv.fovY = fovFromFocal(o.focalLength);
    cv.yawDegrees = o.yaw;
    if (app.orthoView) {
        // Same framing as the perspective view at the target, from far enough back to see everything
        float h = 2.0f * o.distance * std::tan(cv.fovY * 0.5f);
        float back = radius * 4.0f + o.distance;
        cv.position = o.target + dir * back;
        cv.view = lookAtRH(cv.position, o.target, up);
        cv.ortho = true;
        cv.orthoHeight = h;
        cv.proj = orthoRH(h * aspect, h, std::max(back * 0.001f, 1e-4f), back + radius * 20.0f);
        return cv;
    }
    cv.position = o.target + dir * o.distance;
    cv.view = lookAtRH(cv.position, o.target, up);
    float zn = std::max(o.distance * 0.01f, 1e-4f);
    cv.proj = perspectiveRH(cv.fovY, aspect, zn, o.distance + radius * 20.0f);
    return cv;
}

void frameCamera(App& app) {
    if (app.cameraLocked) { showToast(app, "The camera is locked (Scene list > Cameras: the lock on the camera you look through)"); return; }
    app.camAnim = false;
    Vec3 c = (app.boundsMin + app.boundsMax) * 0.5f;
    float radius = std::max(1e-3f, length(app.boundsMax - app.boundsMin) * 0.5f);
    app.orbit.target = c;
    float fov = fovFromFocal(app.orbit.focalLength);
    float aspect = (float)app.viewportW / std::max(1, app.viewportH);
    float halfFov = std::min(fov, 2.0f * std::atan(std::tan(fov * 0.5f) * aspect)) * 0.5f;
    app.orbit.distance = radius / std::sin(halfFov) * 1.05f;
    app.activeCamera = -1;
}

// Frame a box (F on a selection): same fit as framing the whole model
void frameBox(App& app, Vec3 mn, Vec3 mx) {
    app.camAnim = false;
    const Vec3 c = (mn + mx) * 0.5f;
    const float radius = std::max(0.03f, length(mx - mn) * 0.5f);
    app.orbit.target = c;
    float fov = fovFromFocal(app.orbit.focalLength);
    float aspect = (float)app.viewportW / std::max(1, app.viewportH);
    float halfFov = std::min(fov, 2.0f * std::atan(std::tan(fov * 0.5f) * aspect)) * 0.5f;
    app.orbit.distance = radius / std::sin(halfFov) * 1.15f;
    app.activeCamera = -1;
}
