#include "Resources.h"
#include <windows.h>

std::string_view loadResource(int id) {
    HMODULE module = GetModuleHandleW(nullptr);
    HRSRC info = FindResourceW(module, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    if (!info) return {};
    HGLOBAL handle = LoadResource(module, info);
    if (!handle) return {};
    return { static_cast<const char*>(LockResource(handle)), SizeofResource(module, info) };
}
