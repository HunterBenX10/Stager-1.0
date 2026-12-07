// Session history: what happened while Stager ran - what was clicked and changed (with its panel),
// files opened and saved, messages and warnings, script output, errors and crashes. Written to
// %LOCALAPPDATA%\Stager\logs as it happens (so it survives a crash), and shown in the Script Editor's
// History tab, ready to copy or save as a bug report.
#include "StagerApp.h"
#include "imgui_internal.h"
#include <ctime>
#include <deque>

extern void (*GImGuiActionHook)(const char* kind, const char* label);

static std::deque<LogEntry> g_log;
static FILE* g_file = nullptr;
static std::string g_path;
static std::string g_pendingEdit, g_pendingWin;   // a slider being dragged: logged once, when let go
static double g_start = 0;

static std::wstring localAppData() { wchar_t b[MAX_PATH]; DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", b, MAX_PATH); return n > 0 && n < MAX_PATH ? std::wstring(b) : std::wstring(); }

static std::string stamp() {
    std::time_t t = std::time(nullptr);
    std::tm lt;
    localtime_s(&lt, &t);
    char b[32]; std::strftime(b, sizeof(b), "%H:%M:%S", &lt);
    return b;
}

void appLog(int level, const std::string& text) {
    if (text.empty()) return;
    LogEntry e; e.level = level; e.time = stamp(); e.text = text;
    static const char* tags[] = { "info", "did", "warn", "ERROR", "script" };
    if (g_file) {
        fprintf(g_file, "%s [%s] %s\n", e.time.c_str(), tags[std::clamp(level, 0, 4)], text.c_str());
        fflush(g_file);
    }
    g_log.push_back(std::move(e));
    while (g_log.size() > 5000) g_log.pop_front();
}

const std::deque<LogEntry>& appLogEntries() { return g_log; }
const std::string& appLogPath() { return g_path; }

std::string appLogText() {
    std::string s;
    static const char* tags[] = { "info", "did", "warn", "ERROR", "script" };
    for (const LogEntry& e : g_log) s += e.time + " [" + tags[std::clamp(e.level, 0, 4)] + "] " + e.text + "\n";
    return s;
}

// a widget's label as shown ("Build rig##rb" -> "Build rig"; icon glyphs dropped)
static std::string cleanLabel(const char* label) {
    std::string s(label ? label : "");
    size_t h = s.find("##");
    if (h != std::string::npos) s = s.substr(0, h);
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        const unsigned char c = (unsigned char)s[i];
        if (c == 0xEE || c == 0xEF) { i += 2; continue; }   // private-use icon glyphs (3 bytes)
        o += (char)c;
    }
    while (!o.empty() && o.front() == ' ') o.erase(o.begin());
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}

static std::string windowName() {
    ImGuiContext* g = ImGui::GetCurrentContext();
    if (!g || !g->CurrentWindow) return "";
    std::string n = g->CurrentWindow->Name;
    // the docked window's own name, not its child's path ("Rigging Toolkit###rigging/child_1234" -> "Rigging Toolkit")
    size_t sl = n.find('/'); if (sl != std::string::npos) n = n.substr(0, sl);
    size_t h = n.find("##"); if (h != std::string::npos) n = n.substr(0, h);
    return cleanLabel(n.c_str());
}

static void actionHook(const char* kind, const char* label) {
    std::string l = cleanLabel(label);
    std::string w = windowName();
    if (std::string(kind) == "Edit") {
        // a drag sends every frame: remember it, log it once when it's let go
        g_pendingEdit = l.empty() ? "a value" : l;
        g_pendingWin = w;
        return;
    }
    if (l.empty()) l = "(icon)";
    appLog(LogAction, std::string(kind) + ": " + (w.empty() ? "" : w + " > ") + l);
}

static LONG WINAPI crashFilter(EXCEPTION_POINTERS* ep) {
    char b[160];
    snprintf(b, sizeof(b), "Crash: exception 0x%08lX at %p", ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : 0ul,
             ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionAddress : nullptr);
    appLog(LogError, b);
    if (g_file) fflush(g_file);
    return EXCEPTION_CONTINUE_SEARCH;
}

void appLogInit(App& app) {
    // %LOCALAPPDATA%\Stager\logs\stager_<date>_<time>.log, the last 20 kept
    std::wstring dir = localAppData();
    if (!dir.empty()) dir += L"\\Stager";
    if (!dir.empty()) {
        CreateDirectoryW(dir.c_str(), nullptr);
        dir += L"\\logs";
        CreateDirectoryW(dir.c_str(), nullptr);
        std::vector<std::wstring> old;
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((dir + L"\\stager_*.log").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) { do old.push_back(fd.cFileName); while (FindNextFileW(h, &fd)); FindClose(h); }
        std::sort(old.begin(), old.end());
        for (size_t i = 0; i + 19 < old.size(); i++) DeleteFileW((dir + L"\\" + old[i]).c_str());
        std::time_t t = std::time(nullptr);
        std::tm lt; localtime_s(&lt, &t);
        wchar_t nm[64]; wcsftime(nm, 64, L"stager_%Y-%m-%d_%H-%M-%S.log", &lt);
        std::wstring p = dir + L"\\" + nm;
        g_file = _wfopen(p.c_str(), L"wb");
        int len = WideCharToMultiByte(CP_UTF8, 0, p.c_str(), -1, nullptr, 0, nullptr, nullptr);
        g_path.assign(len > 0 ? len - 1 : 0, 0);
        if (len > 1) WideCharToMultiByte(CP_UTF8, 0, p.c_str(), -1, g_path.data(), len, nullptr, nullptr);
    }
    GImGuiActionHook = actionHook;
    SetUnhandledExceptionFilter(crashFilter);
    g_start = ImGui::GetTime();
    appLog(LogInfo, std::string("Stager ") + kVersion + " started. GPU: " + app.renderer.gpuName);
}

// Once a frame: settle a drag that was let go, and notice messages, toasts, warnings and files
void appLogFrame(App& app) {
    ImGuiContext* g = ImGui::GetCurrentContext();
    if (!g_pendingEdit.empty() && g && g->ActiveId == 0) {
        appLog(LogAction, "Changed: " + (g_pendingWin.empty() ? "" : g_pendingWin + " > ") + g_pendingEdit);
        g_pendingEdit.clear();
    }
    static std::string lastMsg, lastToast, lastPath;
    static size_t lastWarn = 0;
    if (app.message != lastMsg) { lastMsg = app.message; if (!lastMsg.empty()) appLog(LogWarn, "Message: " + lastMsg); }
    if (app.toast != lastToast) { lastToast = app.toast; if (!lastToast.empty()) appLog(LogInfo, "Note: " + lastToast); }
    if (app.scene.warnings.size() < lastWarn) lastWarn = 0;
    for (; lastWarn < app.scene.warnings.size(); lastWarn++) appLog(LogWarn, "Warning: " + app.scene.warnings[lastWarn]);
    const std::string p = app.scenePath.empty() ? app.scene.path : app.scenePath;
    if (p != lastPath) { lastPath = p; if (!p.empty()) appLog(LogInfo, "File: " + p); }
}

// A bug report: what Stager and this PC are, the scene, its warnings, and the whole session
std::string bugReportText(App& app) {
    std::string s = "Stager bug report\n=================\n";
    s += std::string("Version: ") + kVersion + "\n";
    s += "GPU: " + app.renderer.gpuName + "\n";
    OSVERSIONINFOW ov = {}; ov.dwOSVersionInfoSize = sizeof(ov);
    typedef LONG(WINAPI * RtlGetVersionFn)(OSVERSIONINFOW*);
    if (auto fn = (RtlGetVersionFn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")) fn(&ov);
    char os[64]; snprintf(os, sizeof(os), "Windows %lu.%lu build %lu", ov.dwMajorVersion, ov.dwMinorVersion, ov.dwBuildNumber);
    s += std::string("OS: ") + os + "\n";
    s += "Scene: " + (app.scenePath.empty() ? app.scene.path : app.scenePath) + "\n";
    char st[256];
    snprintf(st, sizeof(st), "Renderer: %s, %d meshes, %d joints, %zu rig controls, %d lights\n",
             app.settings.rayTraced ? "ray traced" : app.settings.mode == 1 ? "stylized" : "real-time",
             (int)app.scene.meshes.size(), (int)app.scene.joints.size(), g_rig.controls.size(), app.settings.lightCount + 3);
    s += st;
    s += "\nWarnings\n--------\n";
    if (app.scene.warnings.empty()) s += "(none)\n";
    for (const std::string& w : app.scene.warnings) s += "- " + w + "\n";
    s += "\nWhat happened (this session)\n----------------------------\n" + appLogText();
    return s;
}
