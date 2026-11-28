// D3D11 device and swap chain, GPU selection and the settings file.
#include "StagerApp.h"

void createBackBufferRTV() {
    ID3D11Texture2D* bb = nullptr;
    g_swapChain->GetBuffer(0, IID_PPV_ARGS(&bb));
    g_device->CreateRenderTargetView(bb, nullptr, &g_backBufferRTV);
    bb->Release();
}

int savedBackground(int b) { return (b >= 0 && b <= 3) || b == 5 ? b : 0; }

static std::string settingsPath() { return userDataDirectory() + "stager_settings.ini"; }

void loadSettingsFile() {
    FILE* f = _wfopen(toWide(settingsPath()).c_str(), L"rb");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        std::string l(line);
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
        size_t eq = l.find('=');
        if (eq == std::string::npos) continue;
        std::string key = l.substr(0, eq), value = l.substr(eq + 1);
        if (key == "gpu") g_gpuChoice = value;
        if (key == "background") g_bgPresetSaved = std::atoi(value.c_str());
        if (key == "recent" && g_recent.size() < 8) g_recent.push_back(value);
        g_prefKV[key] = value;
    }
    fclose(f);
}

void saveSettingsFile(int bgPreset) {
    FILE* f = _wfopen(toWide(settingsPath()).c_str(), L"wb");
    if (!f) return;
    fprintf(f, "gpu=%s\nbackground=%d\n", g_gpuChoice.c_str(), bgPreset);
    for (const std::string& r : g_recent) fprintf(f, "recent=%s\n", r.c_str());
    writePrefs(f);
    fclose(f);
}

// Lists the GPUs (fastest first) and returns the one to use (caller releases), or null for the default.
static IDXGIAdapter1* pickAdapter() {
    IDXGIFactory1* f1 = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&f1))) return nullptr;
    IDXGIFactory6* f6 = nullptr;
    f1->QueryInterface(__uuidof(IDXGIFactory6), (void**)&f6);

    std::vector<IDXGIAdapter1*> list;
    auto enumerate = [&](DXGI_GPU_PREFERENCE pref, std::vector<IDXGIAdapter1*>& out) {
        for (UINT i = 0;; i++) {
            IDXGIAdapter1* a = nullptr;
            HRESULT hr = f6 ? f6->EnumAdapterByGpuPreference(i, pref, __uuidof(IDXGIAdapter1), (void**)&a)
                            : f1->EnumAdapters1(i, &a);
            if (hr == DXGI_ERROR_NOT_FOUND || !a) break;
            DXGI_ADAPTER_DESC1 d;
            a->GetDesc1(&d);
            if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) { a->Release(); continue; }
            out.push_back(a);
        }
    };
    enumerate(DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, list);
    if (!f6) {
        std::sort(list.begin(), list.end(), [](IDXGIAdapter1* a, IDXGIAdapter1* b) {
            DXGI_ADAPTER_DESC1 da, db; a->GetDesc1(&da); b->GetDesc1(&db);
            return da.DedicatedVideoMemory > db.DedicatedVideoMemory;
        });
    }
    g_gpus.clear();
    for (IDXGIAdapter1* a : list) {
        DXGI_ADAPTER_DESC1 d;
        a->GetDesc1(&d);
        g_gpus.push_back({ toUtf8(d.Description), (size_t)(d.DedicatedVideoMemory / (1024 * 1024)) });
    }

    IDXGIAdapter1* chosen = nullptr;
    if (g_gpuChoice == "power") {
        if (f6) {
            std::vector<IDXGIAdapter1*> low;
            enumerate(DXGI_GPU_PREFERENCE_MINIMUM_POWER, low);
            if (!low.empty()) { chosen = low[0]; chosen->AddRef(); }
            for (auto* a : low) a->Release();
        } else if (!list.empty()) { chosen = list.back(); chosen->AddRef(); }
    } else if (g_gpuChoice != "auto") {
        for (size_t i = 0; i < list.size(); i++)
            if (g_gpus[i].name == g_gpuChoice) { chosen = list[i]; chosen->AddRef(); break; }
    }
    if (!chosen && !list.empty()) { chosen = list[0]; chosen->AddRef(); }
    for (auto* a : list) a->Release();
    if (f6) f6->Release();
    f1->Release();
    return chosen;
}

bool createDevice(HWND hwnd) {
    // Flip model (smoother frame pacing, lower latency on Windows 10/11), with tearing allowed
    // so "Unlimited" frame rate really is; falls back to the old blit model if that fails.
    {
        IDXGIFactory5* f5 = nullptr;
        if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory5), (void**)&f5)) && f5) {
            BOOL allow = FALSE;
            if (SUCCEEDED(f5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow, sizeof(allow))) && allow) g_tearing = true;
            f5->Release();
        }
    }
    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    g_swapFlags = g_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
    sd.Flags = g_swapFlags;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    D3D_FEATURE_LEVEL got;
    HRESULT hr = E_FAIL;
    if (IDXGIAdapter1* adapter = pickAdapter()) {
        hr = D3D11CreateDeviceAndSwapChain(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels, 2,
                                           D3D11_SDK_VERSION, &sd, &g_swapChain, &g_device, &got, &g_context);
        if (hr == E_INVALIDARG)
            hr = D3D11CreateDeviceAndSwapChain(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels + 1, 1,
                                               D3D11_SDK_VERSION, &sd, &g_swapChain, &g_device, &got, &g_context);
        adapter->Release();
    }
    if (FAILED(hr))
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
                                           D3D11_SDK_VERSION, &sd, &g_swapChain, &g_device, &got, &g_context);
    if (hr == E_INVALIDARG)
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels + 1, 1,
                                           D3D11_SDK_VERSION, &sd, &g_swapChain, &g_device, &got, &g_context);
    if (FAILED(hr))
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels + 1, 1,
                                           D3D11_SDK_VERSION, &sd, &g_swapChain, &g_device, &got, &g_context);
    if (FAILED(hr)) {
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD; sd.Flags = 0; g_swapFlags = 0; g_tearing = false;
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels + 1, 1,
                                           D3D11_SDK_VERSION, &sd, &g_swapChain, &g_device, &got, &g_context);
        if (FAILED(hr))
            hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels + 1, 1,
                                               D3D11_SDK_VERSION, &sd, &g_swapChain, &g_device, &got, &g_context);
    }
    if (FAILED(hr)) return false;
    {
        IDXGIDevice1* dd = nullptr;
        if (SUCCEEDED(g_device->QueryInterface(__uuidof(IDXGIDevice1), (void**)&dd)) && dd) { dd->SetMaximumFrameLatency(1); dd->Release(); }
    }
    createBackBufferRTV();
    return true;
}

void destroyDevice() {
    if (g_backBufferRTV) { g_backBufferRTV->Release(); g_backBufferRTV = nullptr; }
    if (g_swapChain) { g_swapChain->Release(); g_swapChain = nullptr; }
    if (g_context) { g_context->Release(); g_context = nullptr; }
    if (g_device) { g_device->Release(); g_device = nullptr; }
}
