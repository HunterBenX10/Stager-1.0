#pragma once
// D3D11 device and swap chain, GPU selection and the settings file.

// D3D11 device / swap chain
inline ID3D11Device* g_device = nullptr;
inline ID3D11DeviceContext* g_context = nullptr;
inline IDXGISwapChain* g_swapChain = nullptr;
inline ID3D11RenderTargetView* g_backBufferRTV = nullptr;
inline UINT g_resizeW = 0, g_resizeH = 0;
inline bool g_occluded = false;
inline std::string g_pendingLoad;   // set by drag & drop
inline bool g_gotInput = true;
// GPU choice + tiny settings file (viewer_settings.ini next to the exe)
struct GpuInfo { std::string name; size_t vramMB = 0; };
inline std::vector<GpuInfo> g_gpus;          // hardware GPUs, fastest first
inline std::string g_gpuChoice = "auto";     // "auto", "power", or a GPU name
inline int g_bgPresetSaved = 5;   // Studio (backdrop) on a first run
inline std::map<std::string, std::string> g_prefKV;   // every key=value from stager_settings.ini
inline std::vector<std::string> g_recent;
inline int g_workspace = 0;
// Panel layouts change between versions: an older saved layout is rebuilt once
inline const int kLayoutVersion = 7;
inline int g_layoutVersion = 0;
struct App;
inline App* g_app = nullptr;
inline bool g_tearing = false;    // the swap chain may present without waiting for vsync
inline UINT g_swapFlags = 0;

void createBackBufferRTV();
int savedBackground(int b);
void loadSettingsFile();
void saveSettingsFile(int bgPreset);
bool createDevice(HWND hwnd);
void destroyDevice();
