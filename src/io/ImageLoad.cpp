#include "ImageLoad.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincodec.h>
#include <cstdlib>
#include <cstring>
#include "stb_image.h"

namespace {
std::wstring widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}
IWICImagingFactory* wicFactory() {
    static IWICImagingFactory* f = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);   // (already set up on this thread: fine either way)
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) f = nullptr;
    }
    return f;
}
unsigned char* decodeFrame(IWICBitmapDecoder* dec, int* w, int* h) {
    IWICImagingFactory* f = wicFactory();
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    unsigned char* px = nullptr;
    if (SUCCEEDED(dec->GetFrame(0, &frame)) && SUCCEEDED(f->CreateFormatConverter(&conv)) &&
        SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        UINT W = 0, H = 0;
        conv->GetSize(&W, &H);
        if (W > 0 && H > 0 && W < 65536 && H < 65536) {
            px = (unsigned char*)std::malloc((size_t)W * H * 4);
            if (px && FAILED(conv->CopyPixels(nullptr, W * 4, W * H * 4, px))) { std::free(px); px = nullptr; }
            if (px) { *w = (int)W; *h = (int)H; }
        }
    }
    if (conv) conv->Release();
    if (frame) frame->Release();
    return px;
}
}

unsigned char* loadImageRGBA(const std::string& path, int* w, int* h) {
    int n = 0;
    if (unsigned char* px = stbi_load(path.c_str(), w, h, &n, 4)) return px;
    IWICImagingFactory* f = wicFactory();
    if (!f) return nullptr;
    IWICBitmapDecoder* dec = nullptr;
    unsigned char* px = nullptr;
    if (SUCCEEDED(f->CreateDecoderFromFilename(widen(path).c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec))) {
        px = decodeFrame(dec, w, h);
        dec->Release();
    }
    return px;
}

unsigned char* loadImageRGBAFromMemory(const void* data, size_t size, int* w, int* h) {
    int n = 0;
    if (unsigned char* px = stbi_load_from_memory((const stbi_uc*)data, (int)size, w, h, &n, 4)) return px;
    IWICImagingFactory* f = wicFactory();
    if (!f || size == 0 || size > 0x7fffffff) return nullptr;
    IWICStream* st = nullptr;
    IWICBitmapDecoder* dec = nullptr;
    unsigned char* px = nullptr;
    if (SUCCEEDED(f->CreateStream(&st)) && SUCCEEDED(st->InitializeFromMemory((BYTE*)data, (DWORD)size)) &&
        SUCCEEDED(f->CreateDecoderFromStream(st, nullptr, WICDecodeMetadataCacheOnDemand, &dec))) {
        px = decodeFrame(dec, w, h);
    }
    if (dec) dec->Release();
    if (st) st->Release();
    return px;
}
