// Open Image Denoise, loaded from its DLL at run time (so Stager runs without it), run on a worker thread.
#include "Denoise.h"
#include <windows.h>
#include <cstring>

namespace denoise {
namespace {

typedef void* OIDNDevice;
typedef void* OIDNBuffer;
typedef void* OIDNFilter;
enum { DEV_DEFAULT = 0, DEV_CPU = 1, DEV_CUDA = 3 };
enum { FORMAT_FLOAT3 = 3 };
enum { QUALITY_FAST = 4, QUALITY_BALANCED = 5, QUALITY_HIGH = 6 };

struct Api {
    OIDNDevice (*newDevice)(int) = nullptr;
    void (*commitDevice)(OIDNDevice) = nullptr;
    int (*getDeviceError)(OIDNDevice, const char**) = nullptr;
    void (*releaseDevice)(OIDNDevice) = nullptr;
    int (*getNumPhysicalDevices)() = nullptr;
    bool (*isCUDADeviceSupported)(int) = nullptr;
    OIDNBuffer (*newBuffer)(OIDNDevice, size_t) = nullptr;
    void (*writeBuffer)(OIDNBuffer, size_t, size_t, const void*) = nullptr;
    void (*readBuffer)(OIDNBuffer, size_t, size_t, void*) = nullptr;
    void (*releaseBuffer)(OIDNBuffer) = nullptr;
    OIDNFilter (*newFilter)(OIDNDevice, const char*) = nullptr;
    void (*setFilterImage)(OIDNFilter, const char*, OIDNBuffer, int, size_t, size_t, size_t, size_t, size_t) = nullptr;
    void (*setFilterBool)(OIDNFilter, const char*, bool) = nullptr;
    void (*setFilterInt)(OIDNFilter, const char*, int) = nullptr;
    void (*commitFilter)(OIDNFilter) = nullptr;
    void (*executeFilter)(OIDNFilter) = nullptr;
    void (*releaseFilter)(OIDNFilter) = nullptr;
};

Api g_api;
bool g_tried = false, g_ok = false;
std::string g_loadError;

template <class F> bool get(HMODULE m, F& f, const char* name) {
    f = reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m, name)));
    return f != nullptr;
}

void load() {
    if (g_tried) return;
    g_tried = true;
    // next to the exe (its folder is searched first for the DLL's own dependencies too)
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir(exe);
    dir = dir.substr(0, dir.find_last_of(L"\\/") + 1);
    HMODULE m = LoadLibraryExW((dir + L"OpenImageDenoise.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!m) { g_loadError = "OpenImageDenoise.dll isn't next to Stager.exe"; return; }
    bool ok = get(m, g_api.newDevice, "oidnNewDevice") && get(m, g_api.commitDevice, "oidnCommitDevice") &&
              get(m, g_api.getDeviceError, "oidnGetDeviceError") && get(m, g_api.releaseDevice, "oidnReleaseDevice") &&
              get(m, g_api.newBuffer, "oidnNewBuffer") && get(m, g_api.writeBuffer, "oidnWriteBuffer") &&
              get(m, g_api.readBuffer, "oidnReadBuffer") && get(m, g_api.releaseBuffer, "oidnReleaseBuffer") &&
              get(m, g_api.newFilter, "oidnNewFilter") && get(m, g_api.setFilterImage, "oidnSetFilterImage") &&
              get(m, g_api.setFilterBool, "oidnSetFilterBool") && get(m, g_api.setFilterInt, "oidnSetFilterInt") &&
              get(m, g_api.commitFilter, "oidnCommitFilter") && get(m, g_api.executeFilter, "oidnExecuteFilter") &&
              get(m, g_api.releaseFilter, "oidnReleaseFilter");
    get(m, g_api.getNumPhysicalDevices, "oidnGetNumPhysicalDevices");
    get(m, g_api.isCUDADeviceSupported, "oidnIsCUDADeviceSupported");
    if (!ok) { g_loadError = "OpenImageDenoise.dll is an unexpected version"; return; }
    g_ok = true;
}

// the job (one at a time)
CRITICAL_SECTION g_cs;
bool g_csInit = false;
volatile LONG g_busy = 0;
struct Job {
    int w = 0, h = 0, device = 0, quality = 2, tag = 0;
    std::vector<float> color, albedo, normal, out;
    std::string deviceName, error;
    bool ready = false;
};
Job g_job;
// devices are slow to make (the GPU one especially): kept for the next job
OIDNDevice g_dev[2] = { nullptr, nullptr };
std::string g_devName[2];

OIDNDevice deviceFor(int choice, std::string& name, std::string& err) {
    const int slot = choice == Cpu ? 1 : 0;
    if (g_dev[slot]) { name = g_devName[slot]; return g_dev[slot]; }
    OIDNDevice d = nullptr;
    if (choice == Gpu) {
        // the NVIDIA GPU if OIDN can use it (CUDA), else whatever it picks (the CPU on most machines)
        bool cuda = false;
        if (g_api.getNumPhysicalDevices && g_api.isCUDADeviceSupported)
            for (int i = 0; i < g_api.getNumPhysicalDevices() && !cuda; i++) cuda = g_api.isCUDADeviceSupported(i);
        d = g_api.newDevice(cuda ? DEV_CUDA : DEV_DEFAULT);
        name = cuda ? "GPU (CUDA)" : "CPU (no supported GPU)";
    } else { d = g_api.newDevice(DEV_CPU); name = "CPU"; }
    if (!d) { err = "couldn't start the denoiser"; return nullptr; }
    g_api.commitDevice(d);
    const char* msg = nullptr;
    if (g_api.getDeviceError(d, &msg) != 0) {
        err = msg ? msg : "the denoiser's device failed";
        g_api.releaseDevice(d);
        if (choice == Gpu) {   // fall back to the CPU
            d = g_api.newDevice(DEV_CPU);
            if (!d) return nullptr;
            g_api.commitDevice(d);
            if (g_api.getDeviceError(d, &msg) != 0) { g_api.releaseDevice(d); return nullptr; }
            name = "CPU (GPU failed)"; err.clear();
        } else return nullptr;
    }
    g_dev[slot] = d; g_devName[slot] = name;
    return d;
}

DWORD WINAPI worker(LPVOID) {
    Job j;
    EnterCriticalSection(&g_cs);
    j.w = g_job.w; j.h = g_job.h; j.device = g_job.device; j.quality = g_job.quality; j.tag = g_job.tag;
    j.color.swap(g_job.color); j.albedo.swap(g_job.albedo); j.normal.swap(g_job.normal);
    LeaveCriticalSection(&g_cs);

    std::string name, err;
    OIDNDevice d = deviceFor(j.device, name, err);
    if (d) {
        const size_t bytes = (size_t)j.w * j.h * 3 * sizeof(float);
        OIDNBuffer bc = g_api.newBuffer(d, bytes), bo = g_api.newBuffer(d, bytes);
        OIDNBuffer ba = j.albedo.size() * sizeof(float) == bytes ? g_api.newBuffer(d, bytes) : nullptr;
        OIDNBuffer bn = (ba && j.normal.size() * sizeof(float) == bytes) ? g_api.newBuffer(d, bytes) : nullptr;
        OIDNFilter f = g_api.newFilter(d, "RT");
        if (bc && bo && f) {
            g_api.writeBuffer(bc, 0, bytes, j.color.data());
            g_api.setFilterImage(f, "color", bc, FORMAT_FLOAT3, j.w, j.h, 0, 0, 0);
            if (ba) g_api.writeBuffer(ba, 0, bytes, j.albedo.data());
            if (bn) g_api.writeBuffer(bn, 0, bytes, j.normal.data());
            // High: denoise the albedo and normal guides first, then tell the main filter they're clean (OIDN's
            // recommended setup for final frames) - with guides it must assume are noisy it plays safe and
            // smooths away fine texture and normal-map detail
            bool cleanAux = false;
            if (j.quality == High && ba && bn) {
                auto prefilter = [&](OIDNBuffer b, const char* name) {
                    OIDNFilter pf = g_api.newFilter(d, "RT");
                    if (!pf) return false;
                    g_api.setFilterImage(pf, name, b, FORMAT_FLOAT3, j.w, j.h, 0, 0, 0);
                    g_api.setFilterImage(pf, "output", b, FORMAT_FLOAT3, j.w, j.h, 0, 0, 0);
                    g_api.setFilterInt(pf, "quality", QUALITY_HIGH);
                    g_api.commitFilter(pf);
                    g_api.executeFilter(pf);
                    g_api.releaseFilter(pf);
                    const char* m2 = nullptr;
                    return g_api.getDeviceError(d, &m2) == 0;
                };
                cleanAux = prefilter(ba, "albedo") && prefilter(bn, "normal");
                if (!cleanAux) { g_api.writeBuffer(ba, 0, bytes, j.albedo.data()); g_api.writeBuffer(bn, 0, bytes, j.normal.data()); }
            }
            if (ba) g_api.setFilterImage(f, "albedo", ba, FORMAT_FLOAT3, j.w, j.h, 0, 0, 0);
            if (bn) g_api.setFilterImage(f, "normal", bn, FORMAT_FLOAT3, j.w, j.h, 0, 0, 0);
            if (cleanAux) g_api.setFilterBool(f, "cleanAux", true);
            g_api.setFilterImage(f, "output", bo, FORMAT_FLOAT3, j.w, j.h, 0, 0, 0);
            g_api.setFilterBool(f, "hdr", true);
            g_api.setFilterInt(f, "quality", j.quality == Fast ? QUALITY_FAST : j.quality == Balanced ? QUALITY_BALANCED : QUALITY_HIGH);
            g_api.commitFilter(f);
            g_api.executeFilter(f);
            const char* msg = nullptr;
            if (g_api.getDeviceError(d, &msg) != 0) err = msg ? msg : "the denoiser failed";
            else { j.out.resize((size_t)j.w * j.h * 3); g_api.readBuffer(bo, 0, bytes, j.out.data()); }
        } else err = "the denoiser ran out of memory";
        if (f) g_api.releaseFilter(f);
        for (OIDNBuffer b : { bc, bo, ba, bn }) if (b) g_api.releaseBuffer(b);
    }
    EnterCriticalSection(&g_cs);
    g_job.out.swap(j.out); g_job.w = j.w; g_job.h = j.h; g_job.tag = j.tag;
    g_job.deviceName = name; g_job.error = err; g_job.ready = true;
    LeaveCriticalSection(&g_cs);
    InterlockedExchange(&g_busy, 0);
    return 0;
}

} // namespace

bool available() { load(); return g_ok; }
const std::string& loadError() { load(); return g_loadError; }
bool busy() { return g_busy != 0; }

bool start(int w, int h, const std::vector<float>& color, const std::vector<float>& albedo, const std::vector<float>& normal,
           int device, int quality, int tag) {
    if (!available() || w <= 0 || h <= 0) return false;
    if (!g_csInit) { InitializeCriticalSection(&g_cs); g_csInit = true; }
    if (InterlockedCompareExchange(&g_busy, 1, 0) != 0) return false;
    EnterCriticalSection(&g_cs);
    g_job.w = w; g_job.h = h; g_job.device = device; g_job.quality = quality; g_job.tag = tag;
    g_job.color = color; g_job.albedo = albedo; g_job.normal = normal; g_job.ready = false;
    LeaveCriticalSection(&g_cs);
    HANDLE t = CreateThread(nullptr, 0, worker, nullptr, 0, nullptr);
    if (!t) { InterlockedExchange(&g_busy, 0); return false; }
    CloseHandle(t);
    return true;
}

bool fetch(std::vector<float>& out, int& w, int& h, int& tag, std::string& deviceName, std::string& error) {
    if (!g_csInit || busy()) return false;
    EnterCriticalSection(&g_cs);
    const bool r = g_job.ready;
    if (r) {
        out.swap(g_job.out); w = g_job.w; h = g_job.h; tag = g_job.tag;
        deviceName = g_job.deviceName; error = g_job.error; g_job.ready = false;
    }
    LeaveCriticalSection(&g_cs);
    return r;
}

} // namespace denoise
