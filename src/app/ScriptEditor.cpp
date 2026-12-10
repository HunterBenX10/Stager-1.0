// Script Editor (Window > Script Editor): Python and Stager commands, like Maya's Script Editor, plus
// the session History (what was clicked, changed, opened, warned) to copy or save as a bug report.
//
// Python is the one installed on this PC (3.10 or newer, from python.org), or Python's "embeddable
// package" unzipped into a folder called python next to Stager.exe. It's loaded when first used, so
// Stager runs the same without it. Scripts get a `stager` module:
//   stager.cmd("frame 24")            any Stager command, returns what it prints
//   stager.get("ctrl:hand_l_ik.tx")   a channel's value       stager.set(channel, value)
//   stager.key(channel[, frame])      key it (now, or at a frame)
//   stager.frame() / stager.set_frame(n)
//   stager.controls() / joints() / meshes() / lights()      names
//   stager.select("hand_l_ik")        pick a rig control
//   stager.log("text")                into the History
#include "StagerApp.h"

// ---------------------------------------------------------------------------------------------
// Stager commands

static int controlByName(const std::string& n) {
    for (int i = 0; i < (int)g_rig.controls.size(); i++) if (n == g_rig.controls[i].name) return i;
    return -1;
}

// "ctrl:hand_l_ik.tx" -> "ctrl:12.tx" (names or numbers both work)
static std::string resolveChan(const std::string& id) {
    if (id.rfind("ctrl:", 0) != 0) return id;
    const size_t dot = id.rfind('.');
    if (dot == std::string::npos) return id;
    const std::string who = id.substr(5, dot - 5);
    if (!who.empty() && std::all_of(who.begin(), who.end(), ::isdigit)) return id;
    const int i = controlByName(who);
    return i >= 0 ? "ctrl:" + std::to_string(i) + id.substr(dot) : id;
}

static bool chanSet(App& app, const std::string& idIn, float v) {
    const std::string id = resolveChan(idIn);
    std::string obj, a; splitChan(id, obj, a);
    const int k = trsIndex(a);
    if (k >= 0) {
        Mat4* m = chanMatrix(app, obj);
        if (!m) return false;
        const int ro = chanRotOrder(obj);
        float trs[9]; matrixTRS(*m, trs, ro);
        trs[k] = v;
        *m = trsMatrix(trs, ro);
    } else {
        float* f = chanFloat(app, obj, a);
        if (!f) return false;
        *f = v;
    }
    app.timeJumped = true;
    return true;
}

std::string runStagerCommand(App& app, const std::string& lineIn) {
    std::string line = lineIn;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    while (!line.empty() && line.front() == ' ') line.erase(line.begin());
    if (line.empty() || line[0] == '#') return "";
    std::vector<std::string> w;
    {
        std::string cur; bool q = false;
        for (char c : line) {
            if (c == '"') { q = !q; continue; }
            if (c == ' ' && !q) { if (!cur.empty()) w.push_back(cur); cur.clear(); } else cur += c;
        }
        if (!cur.empty()) w.push_back(cur);
    }
    const std::string& c = w[0];
    auto rest = [&](size_t from) { std::string s; for (size_t i = from; i < w.size(); i++) s += (i > from ? " " : "") + w[i]; return s; };
    const double fps = std::max(1.0, app.scene.fps);
    if (c == "help") return
        "frame [n]              the current frame (go to n)\n"
        "get <channel>          a value: ctrl:<control>.tx ty tz rx ry rz sx sy sz, or an attribute (ikfk, fist ...)\n"
        "set <channel> <value>  set it\n"
        "key <channel> [frame]  key it now (or at a frame)\n"
        "list controls|joints|meshes|lights|curves\n"
        "select <control>       pick a rig control\n"
        "open <file>            open a scene or model\n"
        "undo / redo\n"
        "log <text>             a line in the History\n"
        "report                 save a bug report";
    if (c == "frame") {
        if (w.size() > 1) { app.time = std::atof(w[1].c_str()) / fps; app.playing = false; app.timeJumped = true; }
        return std::to_string((int)std::llround(app.time * fps));
    }
    if (c == "get" && w.size() > 1) {
        float v;
        if (!chanGet(app, resolveChan(w[1]), v)) return "No channel " + w[1];
        char b[32]; snprintf(b, sizeof(b), "%g", v); return b;
    }
    if (c == "set" && w.size() > 2) return chanSet(app, w[1], (float)std::atof(w[2].c_str())) ? "" : "No channel " + w[1];
    if (c == "key" && w.size() > 1) {
        const double t = w.size() > 2 ? std::atof(w[2].c_str()) / fps : app.time;
        float v;
        const std::string id = resolveChan(w[1]);
        if (!chanGet(app, id, v)) return "No channel " + w[1];
        setKey(app, id, t);
        return "";
    }
    if (c == "list" && w.size() > 1) {
        std::string o;
        if (w[1] == "controls") for (const RigControl& rc : g_rig.controls) o += std::string(rc.name) + "\n";
        else if (w[1] == "joints") { for (const Joint& j : app.scene.joints) if (j.node >= 0) o += app.scene.nodeNames[j.node] + "\n"; }
        else if (w[1] == "meshes") { for (const Mesh& m : app.scene.meshes) if (!m.deleted) o += m.name + "\n"; }
        else if (w[1] == "lights") { o = "Key light\nFill light\nRim light\n"; for (int i = 0; i < app.settings.lightCount; i++) o += std::string(app.settings.lights[i].name) + "\n"; }
        else if (w[1] == "curves") { for (const RigCurve& rc : g_curves) o += rc.name + "\n"; }
        else return "list controls|joints|meshes|lights|curves";
        if (!o.empty()) o.pop_back();
        return o;
    }
    if (c == "select" && w.size() > 1) {
        const int i = controlByName(rest(1));
        if (i < 0) return "No control " + rest(1);
        g_rig.sel = i; app.selKind = App::SelNone; app.selIndex = -1;
        return "";
    }
    if (c == "open" && w.size() > 1) { openAny(app, rest(1)); return ""; }
    if (c == "undo") { undo(app); return ""; }
    if (c == "redo") { redo(app); return ""; }
    if (c == "log") { appLog(LogScript, rest(1)); return ""; }
    if (c == "report") {
        std::string p = saveFileDialog(app.hwnd, L"Text (*.txt)\0*.txt\0", L"txt", "Stager bug report.txt");
        if (p.empty()) return "";
        std::string r = bugReportText(app);
        FILE* f = _wfopen(toWide(p).c_str(), L"wb");
        if (!f) return "Couldn't write " + p;
        fwrite(r.data(), 1, r.size(), f); fclose(f);
        return "Saved " + p;
    }
    return "Unknown command: " + c + "  (help lists them)";
}

// ---------------------------------------------------------------------------------------------
// Python, loaded on first use (no Python headers or import library: the few calls by name)

typedef void PyObj;
struct PyMethodDefS { const char* name; PyObj* (*meth)(PyObj*, PyObj*); int flags; const char* doc; };
struct PyApi {
    HMODULE dll = nullptr;
    std::string path, error;
    bool tried = false, ready = false;
    void (*InitializeEx)(int) = nullptr;
    int (*RunSimpleStringFlags)(const char*, void*) = nullptr;
    PyObj* (*ImportAddModule)(const char*) = nullptr;
    PyObj* (*CFunctionNewEx)(PyMethodDefS*, PyObj*, PyObj*) = nullptr;
    int (*SetAttrString)(PyObj*, const char*, PyObj*) = nullptr;
    int (*ArgParseTuple)(PyObj*, const char*, ...) = nullptr;
    PyObj* (*UnicodeFromString)(const char*) = nullptr;
    PyObj* (*FloatFromDouble)(double) = nullptr;
    PyObj* (*LongFromLong)(long) = nullptr;
    PyObj* (*ListNew)(intptr_t) = nullptr;
    int (*ListAppend)(PyObj*, PyObj*) = nullptr;
    void (*IncRef)(PyObj*) = nullptr;
    void (*DecRef)(PyObj*) = nullptr;
    void (*ErrSetString)(PyObj*, const char*) = nullptr;
    PyObj* None = nullptr;
    PyObj** ExcRuntime = nullptr;
};
static PyApi g_py;
static App* g_pyApp = nullptr;
static std::string g_out;   // the Output pane

static void outText(const std::string& s, int level = LogScript) {
    g_out += s;
    if (g_out.size() > 400000) g_out.erase(0, g_out.size() - 300000);
    if (!s.empty() && s != "\n") appLog(level, s.back() == '\n' ? s.substr(0, s.size() - 1) : s);
}

static PyObj* pyNone() { g_py.IncRef(g_py.None); return g_py.None; }
static PyObj* pyErr(const std::string& m) { g_py.ErrSetString(*g_py.ExcRuntime, m.c_str()); return nullptr; }
static PyObj* pyList(const std::vector<std::string>& v) {
    PyObj* l = g_py.ListNew(0);
    for (const std::string& s : v) { PyObj* u = g_py.UnicodeFromString(s.c_str()); g_py.ListAppend(l, u); g_py.DecRef(u); }
    return l;
}

static PyObj* py_write(PyObj*, PyObj* a) { const char* s = nullptr; int err = 0; if (!g_py.ArgParseTuple(a, "s|i", &s, &err)) return nullptr; outText(s ? s : "", err ? LogError : LogScript); return pyNone(); }
static PyObj* py_cmd(PyObj*, PyObj* a) { const char* s = nullptr; if (!g_py.ArgParseTuple(a, "s", &s)) return nullptr; return g_py.UnicodeFromString(runStagerCommand(*g_pyApp, s).c_str()); }
static PyObj* py_get(PyObj*, PyObj* a) {
    const char* s = nullptr; if (!g_py.ArgParseTuple(a, "s", &s)) return nullptr;
    float v; if (!chanGet(*g_pyApp, resolveChan(s), v)) return pyErr(std::string("No channel ") + s);
    return g_py.FloatFromDouble(v);
}
static PyObj* py_set(PyObj*, PyObj* a) {
    const char* s = nullptr; double v = 0; if (!g_py.ArgParseTuple(a, "sd", &s, &v)) return nullptr;
    if (!chanSet(*g_pyApp, s, (float)v)) return pyErr(std::string("No channel ") + s);
    return pyNone();
}
static PyObj* py_key(PyObj*, PyObj* a) {
    const char* s = nullptr; double f = -1e9; if (!g_py.ArgParseTuple(a, "s|d", &s, &f)) return nullptr;
    std::string r = runStagerCommand(*g_pyApp, std::string("key \"") + s + "\"" + (f > -1e8 ? " " + std::to_string(f) : ""));
    if (!r.empty()) return pyErr(r);
    return pyNone();
}
static PyObj* py_frame(PyObj*, PyObj*) { return g_py.LongFromLong((long)std::llround(g_pyApp->time * std::max(1.0, g_pyApp->scene.fps))); }
static PyObj* py_setframe(PyObj*, PyObj* a) { double f = 0; if (!g_py.ArgParseTuple(a, "d", &f)) return nullptr; runStagerCommand(*g_pyApp, "frame " + std::to_string(f)); return pyNone(); }
static PyObj* listOf(const char* what) {
    std::string r = runStagerCommand(*g_pyApp, std::string("list ") + what);
    std::vector<std::string> v; size_t p = 0;
    while (p < r.size()) { size_t e = r.find('\n', p); if (e == std::string::npos) e = r.size(); v.push_back(r.substr(p, e - p)); p = e + 1; }
    return pyList(v);
}
static PyObj* py_controls(PyObj*, PyObj*) { return listOf("controls"); }
static PyObj* py_joints(PyObj*, PyObj*) { return listOf("joints"); }
static PyObj* py_meshes(PyObj*, PyObj*) { return listOf("meshes"); }
static PyObj* py_lights(PyObj*, PyObj*) { return listOf("lights"); }
static PyObj* py_select(PyObj*, PyObj* a) { const char* s = nullptr; if (!g_py.ArgParseTuple(a, "s", &s)) return nullptr; std::string r = runStagerCommand(*g_pyApp, std::string("select ") + s); if (!r.empty()) return pyErr(r); return pyNone(); }
static PyObj* py_log(PyObj*, PyObj* a) { const char* s = nullptr; if (!g_py.ArgParseTuple(a, "s", &s)) return nullptr; appLog(LogScript, s); return pyNone(); }

static PyMethodDefS g_methods[] = {
    { "_write", py_write, 1, nullptr }, { "cmd", py_cmd, 1, "Run a Stager command" }, { "get", py_get, 1, "A channel's value" },
    { "set", py_set, 1, "Set a channel" }, { "key", py_key, 1, "Key a channel" }, { "frame", py_frame, 1, "The current frame" },
    { "set_frame", py_setframe, 1, "Go to a frame" }, { "controls", py_controls, 1, "Rig control names" }, { "joints", py_joints, 1, "Joint names" },
    { "meshes", py_meshes, 1, "Mesh names" }, { "lights", py_lights, 1, "Light names" }, { "select", py_select, 1, "Pick a rig control" },
    { "log", py_log, 1, "A line in the History" },
};

static std::wstring localAppData() { wchar_t b[MAX_PATH]; DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", b, MAX_PATH); return n > 0 && n < MAX_PATH ? std::wstring(b) : std::wstring(); }
static std::wstring exeDir() {
    wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s(p); size_t k = s.find_last_of(L"\\/"); return k == std::wstring::npos ? L"." : s.substr(0, k);
}
static bool fileThere(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// Where Python lives: python\ next to Stager, then the usual installs (newest first), then PATH
static bool loadPython() {
    if (g_py.tried) return g_py.ready;
    g_py.tried = true;
    std::vector<std::wstring> dirs = { exeDir() + L"\\python" };
    const std::wstring la = localAppData();
    if (!la.empty()) for (int v = 14; v >= 10; v--) dirs.push_back(la + L"\\Programs\\Python\\Python3" + std::to_wstring(v));
    for (int v = 14; v >= 10; v--) dirs.push_back(L"C:\\Program Files\\Python3" + std::to_wstring(v));
    HMODULE h = nullptr; std::wstring home;
    for (const std::wstring& d : dirs) {
        for (int v = 14; v >= 10 && !h; v--) {
            const std::wstring dll = d + L"\\python3" + std::to_wstring(v) + L".dll";
            // its standard library has to be there (a regular install, or the embeddable package's zip)
            if (!fileThere(dll) || !(fileThere(d + L"\\Lib\\os.py") || fileThere(d + L"\\python3" + std::to_wstring(v) + L".zip"))) continue;
            h = LoadLibraryExW(dll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
            if (h) { home = d; g_py.path = std::string(dll.begin(), dll.end()); }
        }
        if (h) break;
    }
    if (!h) { g_py.error = "Python wasn't found. Install Python 3.10 or newer from python.org (for you only, the default),\nor unzip Python's \"embeddable package\" into a folder called python next to Stager.exe."; return false; }
    g_py.dll = h;
    auto F = [&](const char* nm) { return (void*)GetProcAddress(h, nm); };
#define GETF(field, nm) g_py.field = (decltype(g_py.field))F(nm); if (!g_py.field) { g_py.error = std::string("This Python is missing ") + nm; return false; }
    GETF(InitializeEx, "Py_InitializeEx"); GETF(RunSimpleStringFlags, "PyRun_SimpleStringFlags"); GETF(ImportAddModule, "PyImport_AddModule");
    GETF(CFunctionNewEx, "PyCFunction_NewEx"); GETF(SetAttrString, "PyObject_SetAttrString"); GETF(ArgParseTuple, "PyArg_ParseTuple");
    GETF(UnicodeFromString, "PyUnicode_FromString"); GETF(FloatFromDouble, "PyFloat_FromDouble"); GETF(LongFromLong, "PyLong_FromLong");
    GETF(ListNew, "PyList_New"); GETF(ListAppend, "PyList_Append"); GETF(IncRef, "Py_IncRef"); GETF(DecRef, "Py_DecRef");
    GETF(ErrSetString, "PyErr_SetString");
    g_py.None = (PyObj*)F("_Py_NoneStruct");
    g_py.ExcRuntime = (PyObj**)F("PyExc_RuntimeError");
    if (!g_py.None || !g_py.ExcRuntime) { g_py.error = "This Python is missing its None / RuntimeError"; return false; }
#undef GETF
    // its home: where its standard library is (the embeddable package's ._pth file has the last word)
    static std::wstring homeKeep; homeKeep = home;
    SetEnvironmentVariableW(L"PYTHONHOME", home.c_str());
    SetEnvironmentVariableW(L"PYTHONIOENCODING", L"utf-8");
    _wputenv_s(L"PYTHONHOME", home.c_str());
    if (auto setHome = (void (*)(const wchar_t*))F("Py_SetPythonHome")) setHome(homeKeep.c_str());
    g_py.InitializeEx(0);
    PyObj* mod = g_py.ImportAddModule("stager");
    if (!mod) { g_py.error = "Couldn't make the stager module"; return false; }
    for (PyMethodDefS& m : g_methods) {
        PyObj* fn = g_py.CFunctionNewEx(&m, nullptr, nullptr);
        if (fn) { g_py.SetAttrString(mod, m.name, fn); g_py.DecRef(fn); }
    }
    g_py.RunSimpleStringFlags(
        "import sys, stager\n"
        "class _StagerOut:\n"
        "    def __init__(self, err): self.err = err\n"
        "    def write(self, t):\n"
        "        stager._write(str(t), self.err)\n"
        "        return len(t)\n"
        "    def flush(self): pass\n"
        "sys.stdout = _StagerOut(0)\n"
        "sys.stderr = _StagerOut(1)\n"
        "sys.modules['stager'] = stager\n", nullptr);
    g_py.ready = true;
    appLog(LogInfo, "Python: " + g_py.path);
    return true;
}

// ---------------------------------------------------------------------------------------------
// The window

static std::string scriptFile() {
    std::wstring p = localAppData();
    if (!p.empty()) p += L"\\Stager\\script_editor.txt";
    return std::string(p.begin(), p.end());
}

void scriptEditorWindow(App& app) {
    if (!app.showScript) return;
    static std::string code;
    static bool loaded = false;
    static int lang = 0;   // 0 Python, 1 Stager commands
    if (!loaded) {
        loaded = true;
        if (FILE* f = _wfopen(toWide(scriptFile()).c_str(), L"rb")) {
            char b[4096]; size_t r; while ((r = fread(b, 1, sizeof(b), f)) > 0) code.append(b, r); fclose(f);
            if (!code.empty() && (code[0] == '0' || code[0] == '1') && code.size() > 1 && code[1] == '\n') { lang = code[0] - '0'; code.erase(0, 2); }
        }
        if (code.empty()) code = "# Python: the stager module drives the app\nimport stager\nprint(stager.controls()[:5])\n";
    }
    ImGui::SetNextWindowSize(ImVec2(720, 520), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Script Editor###scripteditor", &app.showScript)) { ImGui::End(); return; }
    g_pyApp = &app;
    auto run = [&]() {
        if (FILE* f = _wfopen(toWide(scriptFile()).c_str(), L"wb")) { std::string s = std::to_string(lang) + "\n" + code; fwrite(s.data(), 1, s.size(), f); fclose(f); }
        appLog(LogScript, std::string("Run ") + (lang == 0 ? "Python" : "commands") + " (" + std::to_string(std::count(code.begin(), code.end(), '\n') + 1) + " lines)");
        if (lang == 0) {
            if (!loadPython()) { outText(g_py.error + "\n", LogError); return; }
            g_py.RunSimpleStringFlags(code.c_str(), nullptr);
        } else {
            size_t p = 0;
            while (p <= code.size()) {
                size_t e = code.find('\n', p); if (e == std::string::npos) e = code.size();
                const std::string line = code.substr(p, e - p);
                const std::string r = runStagerCommand(app, line);
                if (!line.empty() && line[0] != '#') outText("> " + line + "\n");
                if (!r.empty()) outText(r + "\n");
                p = e + 1;
            }
        }
    };
    if (ImGui::BeginTabBar("##setabs")) {
        if (ImGui::BeginTabItem("Script")) {
            const ImVec4 well = ImVec4(0.07f, 0.07f, 0.08f, 1.0f);     // the places to read and type: darker wells
            const ImVec4 edge = ImVec4(0.32f, 0.33f, 0.36f, 1.0f);
            // the bar: language, Run, and the file buttons
            const char* langs[] = { "Python", "Stager commands" };
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
            ImGui::Combo("##lang", &lang, langs, 2);
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.45f, 0.25f, 1));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.55f, 0.3f, 1));
            if (ImGui::Button("  Run  ")) run();
            ImGui::PopStyleColor(2);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Ctrl+Enter");
            ImGui::SameLine();
            if (ImGui::Button("Open...")) {
                std::string p = openFileDialog(app.hwnd, L"Scripts (*.py;*.txt)\0*.py;*.txt\0All files\0*.*\0");
                if (!p.empty()) if (FILE* f = _wfopen(toWide(p).c_str(), L"rb")) { code.clear(); char b[4096]; size_t r; while ((r = fread(b, 1, sizeof(b), f)) > 0) code.append(b, r); fclose(f); lang = p.size() > 3 && p.substr(p.size() - 3) == ".py" ? 0 : lang; }
            }
            ImGui::SameLine();
            if (ImGui::Button("Save...")) {
                std::string p = saveFileDialog(app.hwnd, lang == 0 ? L"Python (*.py)\0*.py\0" : L"Text (*.txt)\0*.txt\0", lang == 0 ? L"py" : L"txt", lang == 0 ? "script.py" : "commands.txt");
                if (!p.empty()) if (FILE* f = _wfopen(toWide(p).c_str(), L"wb")) { fwrite(code.data(), 1, code.size(), f); fclose(f); }
            }
            if (lang == 0) {
                ImGui::SameLine();
                if (g_py.ready) ImGui::TextDisabled("Python ready");
                else if (g_py.tried) ImGui::TextColored(ImVec4(1, 0.6f, 0.3f, 1), "No Python (see Output)");
            }
            const float avail = ImGui::GetContentRegionAvail().y;
            // what you type
            ImGui::TextDisabled(lang == 0 ? "Type Python here" : "Type commands here (one per line - help lists them)");
            const float codeH = std::max(ImGui::GetFrameHeight() * 4, avail * 0.55f);
            static std::vector<char> buf;
            if (buf.size() < code.size() + 65536 || std::string(buf.data()) != code) { buf.assign(code.size() + 65536, 0); std::memcpy(buf.data(), code.data(), code.size()); }
            ImGui::PushStyleColor(ImGuiCol_FrameBg, well);
            ImGui::PushStyleColor(ImGuiCol_Border, edge);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 6));
            if (ImGui::InputTextMultiline("##code", buf.data(), buf.size(), ImVec2(-1, codeH), ImGuiInputTextFlags_AllowTabInput)) code = buf.data();
            const bool codeFocused = ImGui::IsItemFocused();
            if (code.empty() && !ImGui::IsItemActive()) {
                const ImVec2 p0 = ImGui::GetItemRectMin();
                ImGui::GetWindowDrawList()->AddText(ImVec2(p0.x + 8, p0.y + 6), IM_COL32(120, 120, 128, 255), lang == 0 ? "print(stager.controls())" : "frame 24");
            }
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(2);
            if (codeFocused && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Enter, false)) run();
            // what comes back
            ImGui::TextDisabled("Output");
            ImGui::SameLine(ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("Copy  Clear").x - ImGui::GetStyle().FramePadding.x * 4);
            if (ImGui::SmallButton("Copy")) ImGui::SetClipboardText(g_out.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear")) g_out.clear();
            ImGui::PushStyleColor(ImGuiCol_ChildBg, well);
            ImGui::PushStyleColor(ImGuiCol_Border, edge);
            ImGui::BeginChild("##out", ImVec2(0, 0), ImGuiChildFlags_Borders);
            if (g_out.empty()) ImGui::TextDisabled("Results, print() and errors show here.");
            else ImGui::TextUnformatted(g_out.c_str());
            if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4) ImGui::SetScrollHereY(1.0f);
            ImGui::EndChild();
            ImGui::PopStyleColor(2);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("History")) {
            static bool showClicks = true;
            ImGui::Checkbox("Clicks and changes", &showClicks);
            ImGui::SameLine();
            if (ImGui::Button("Copy all")) ImGui::SetClipboardText(appLogText().c_str());
            ImGui::SameLine();
            if (ImGui::Button("Copy warnings")) {
                std::string s;
                for (const LogEntry& e : appLogEntries()) if (e.level == LogWarn || e.level == LogError) s += e.time + " " + e.text + "\n";
                for (const std::string& w : app.scene.warnings) s += w + "\n";
                ImGui::SetClipboardText(s.c_str());
                showToast(app, "Warnings copied");
            }
            ImGui::SameLine();
            if (ImGui::Button("Save bug report...")) { std::string r = runStagerCommand(app, "report"); if (!r.empty()) showToast(app, r); }
            ImGui::SameLine();
            if (ImGui::Button("Logs folder")) {
                std::string p = appLogPath(); size_t k = p.find_last_of("\\/");
                if (k != std::string::npos) ShellExecuteW(nullptr, L"open", toWide(p.substr(0, k)).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
            ImGui::BeginChild("##hist", ImVec2(0, 0), ImGuiChildFlags_Borders);
            static const ImVec4 cols[] = { ImVec4(0.75f, 0.75f, 0.78f, 1), ImVec4(0.55f, 0.6f, 0.68f, 1), ImVec4(1.0f, 0.72f, 0.3f, 1), ImVec4(1.0f, 0.4f, 0.4f, 1), ImVec4(0.5f, 0.85f, 0.6f, 1) };
            const auto& es = appLogEntries();
            ImGuiListClipper clip;
            std::vector<int> rows;
            for (int i = 0; i < (int)es.size(); i++) if (showClicks || es[i].level != LogAction) rows.push_back(i);
            clip.Begin((int)rows.size());
            while (clip.Step())
                for (int r = clip.DisplayStart; r < clip.DisplayEnd; r++) {
                    const LogEntry& e = es[rows[r]];
                    ImGui::TextDisabled("%s", e.time.c_str());
                    ImGui::SameLine();
                    ImGui::PushStyleColor(ImGuiCol_Text, cols[std::clamp(e.level, 0, 4)]);
                    ImGui::TextUnformatted(e.text.c_str());
                    ImGui::PopStyleColor();
                }
            if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4) ImGui::SetScrollHereY(1.0f);
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}
