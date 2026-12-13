#include "ShaderCache.h"
#include <windows.h>
#include <d3dcompiler.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace shadercache {
namespace {

uint64_t fnv(uint64_t h, const void* data, size_t n) {
    const unsigned char* p = (const unsigned char*)data;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

std::wstring cacheDir() {
    const wchar_t* base = _wgetenv(L"LOCALAPPDATA");
    if (!base || !*base) return L"";
    std::wstring dir = std::wstring(base) + L"\\Stager";
    CreateDirectoryW(dir.c_str(), nullptr);
    dir += L"\\ShaderCache";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

bool readFile(const std::wstring& path, std::vector<char>& out) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    bool ok = n > 16;
    if (ok) { out.resize((size_t)n); ok = fread(out.data(), 1, (size_t)n, f) == (size_t)n; }
    fclose(f);
    return ok;
}

void writeFile(const std::wstring& path, const void* data, size_t n) {
    // write a temp file, then swap it in, so a crash never leaves half a shader behind
    wchar_t tmp[32];
    swprintf(tmp, 32, L".%lu.tmp", (unsigned long)GetCurrentThreadId());
    const std::wstring t = path + tmp;
    FILE* f = _wfopen(t.c_str(), L"wb");
    if (!f) return;
    const bool ok = fwrite(data, 1, n, f) == n;
    fclose(f);
    if (!ok || !MoveFileExW(t.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) DeleteFileW(t.c_str());
}

}

bool compile(const char* src, const char* entry, const char* target, unsigned flags,
             std::vector<char>& out, std::string& error) {
    uint64_t key = 1469598103934665603ull;
    key = fnv(key, src, strlen(src));
    key = fnv(key, entry, strlen(entry) + 1);
    key = fnv(key, target, strlen(target) + 1);
    key = fnv(key, &flags, sizeof(flags));
    const std::wstring dir = cacheDir();
    std::wstring path;
    if (!dir.empty()) {
        wchar_t name[160];
        swprintf(name, 160, L"\\%hs_%016llx.cso", entry, (unsigned long long)key);
        path = dir + name;
        if (readFile(path, out)) return true;
    }
    ID3DBlob* blob = nullptr;
    ID3DBlob* errors = nullptr;
    HRESULT hr = D3DCompile(src, strlen(src), entry, nullptr, nullptr, entry, target, flags, 0, &blob, &errors);
    if (FAILED(hr) || !blob) {
        error = errors ? (const char*)errors->GetBufferPointer() : "D3DCompile error (is d3dcompiler_47.dll missing?)";
        if (errors) errors->Release();
        if (blob) blob->Release();
        return false;
    }
    if (errors) errors->Release();
    out.assign((const char*)blob->GetBufferPointer(), (const char*)blob->GetBufferPointer() + blob->GetBufferSize());
    blob->Release();
    if (!path.empty()) writeFile(path, out.data(), out.size());
    return true;
}

}
