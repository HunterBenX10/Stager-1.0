// String, path and small math helpers.
#include "StagerApp.h"

// Small helpers
std::string toUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring toWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

std::string exeDirectory() {
    wchar_t buf[MAX_PATH];
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring p(buf);
    return toUtf8(p.substr(0, p.find_last_of(L"\\/") + 1));
}

static std::string knownFolder(REFKNOWNFOLDERID id) {
    PWSTR path = nullptr;
    std::string out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &path))) out = toUtf8(path);
    CoTaskMemFree(path);
    return out;
}

// A copy unzipped with "Stager.portable" beside the exe keeps everything in its own folder;
// an installed copy writes to the user's profile instead (Program Files is read-only).
bool isPortable() {
    static const bool portable = std::filesystem::exists(std::filesystem::u8path(exeDirectory() + "Stager.portable"));
    return portable;
}

std::string userDataDirectory() {
    static const std::string dir = [] {
        if (isPortable()) return exeDirectory();
        std::string d = knownFolder(FOLDERID_LocalAppData) + "\\Stager\\";
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::u8path(d), ec);
        return d;
    }();
    return dir;
}

std::string defaultRenderFolder() {
    if (isPortable()) return exeDirectory() + "renders";
    return knownFolder(FOLDERID_Documents) + "\\Stager\\Renders";
}

std::string openFileDialog(HWND owner, const wchar_t* filter) {
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return {};
    return toUtf8(file);
}

// Save As: returns the chosen path (with defExt added if the user typed none), or "".
std::string saveFileDialog(HWND owner, const wchar_t* filter, const wchar_t* defExt, const std::string& suggested) {
    wchar_t file[MAX_PATH] = L"";
    std::wstring w = toWide(suggested);
    wcsncpy(file, w.c_str(), MAX_PATH - 1);
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = defExt;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) return {};
    return toUtf8(file);
}

// Windows' folder picker (Vista+ style). "" if cancelled.
std::string pickFolderDialog(HWND owner, const std::string& start) {
    std::string out;
    HRESULT ci = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IFileOpenDialog* dlg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog, (void**)&dlg)) && dlg) {
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        IShellItem* folder = nullptr;
        if (!start.empty() && SUCCEEDED(SHCreateItemFromParsingName(toWide(start).c_str(), nullptr, IID_IShellItem, (void**)&folder)) && folder) { dlg->SetFolder(folder); folder->Release(); }
        if (SUCCEEDED(dlg->Show(owner))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item)) && item) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) { out = toUtf8(path); CoTaskMemFree(path); }
                item->Release();
            }
        }
        dlg->Release();
    }
    if (SUCCEEDED(ci)) CoUninitialize();
    return out;
}

std::string openImageDialog(HWND owner) {
    return openFileDialog(owner, L"Images (*.png;*.jpg;*.jpeg;*.tga;*.bmp;*.psd;*.tif;*.tiff;*.dds)\0*.png;*.jpg;*.jpeg;*.tga;*.bmp;*.psd;*.tif;*.tiff;*.dds\0All files\0*.*\0");
}

std::string stemName(const std::string& file) {
    size_t dot = file.find_last_of('.');
    std::string s = dot == std::string::npos ? file : file.substr(0, dot);
    for (char& c : s) if (c == ' ' || c == '\\' || c == '/' || c == ':') c = '_';
    return s.empty() ? std::string("shot") : s;
}

Mat4 rotationY(float degrees) {
    float a = degrees * kPi / 180.0f, c = std::cos(a), s = std::sin(a);
    Mat4 r = Mat4::identity();
    r.m[0][0] = c; r.m[0][2] = s; r.m[2][0] = -s; r.m[2][2] = c;
    return r;
}

Mat4 translation(const Vec3& t) {
    Mat4 r = Mat4::identity();
    r.m[0][3] = t.x; r.m[1][3] = t.y; r.m[2][3] = t.z;
    return r;
}
