// VideoWriter.cpp - Media Foundation sink writer: RGB32 frames in, H.264 MP4 out.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <strmif.h>
#include <codecapi.h>
#include <algorithm>
#include <cstring>
#include <vector>
#include "VideoWriter.h"

// Media Foundation is loaded at runtime, so Stager still starts on Windows "N" editions
// that don't have it (only MP4 output is unavailable there).
namespace {
struct MF {
    HMODULE plat = nullptr, rw = nullptr;
    HRESULT (WINAPI* Startup)(ULONG, DWORD) = nullptr;
    HRESULT (WINAPI* Shutdown)() = nullptr;
    HRESULT (WINAPI* CreateAttributes)(IMFAttributes**, UINT32) = nullptr;
    HRESULT (WINAPI* CreateMediaType)(IMFMediaType**) = nullptr;
    HRESULT (WINAPI* CreateMemoryBuffer)(DWORD, IMFMediaBuffer**) = nullptr;
    HRESULT (WINAPI* CreateSample)(IMFSample**) = nullptr;
    HRESULT (WINAPI* CreateSinkWriterFromURL)(LPCWSTR, IMFByteStream*, IMFAttributes*, IMFSinkWriter**) = nullptr;
    bool load() {
        if (Startup) return true;
        plat = LoadLibraryW(L"mfplat.dll");
        rw = LoadLibraryW(L"mfreadwrite.dll");
        if (!plat || !rw) return false;
        Startup = (decltype(Startup))(void*)GetProcAddress(plat, "MFStartup");
        Shutdown = (decltype(Shutdown))(void*)GetProcAddress(plat, "MFShutdown");
        CreateAttributes = (decltype(CreateAttributes))(void*)GetProcAddress(plat, "MFCreateAttributes");
        CreateMediaType = (decltype(CreateMediaType))(void*)GetProcAddress(plat, "MFCreateMediaType");
        CreateMemoryBuffer = (decltype(CreateMemoryBuffer))(void*)GetProcAddress(plat, "MFCreateMemoryBuffer");
        CreateSample = (decltype(CreateSample))(void*)GetProcAddress(plat, "MFCreateSample");
        CreateSinkWriterFromURL = (decltype(CreateSinkWriterFromURL))(void*)GetProcAddress(rw, "MFCreateSinkWriterFromURL");
        bool ok = Startup && Shutdown && CreateAttributes && CreateMediaType && CreateMemoryBuffer && CreateSample && CreateSinkWriterFromURL;
        if (!ok) Startup = nullptr;
        return ok;
    }
} g_mf;
}

static std::wstring widen(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

// Encoder settings (GUIDs from codecapi.h, defined here so no extra import library is needed)
static const GUID kRateControl = { 0x1c0608e9, 0x370c, 0x4710, { 0x8a, 0x58, 0xcb, 0x61, 0x81, 0xc4, 0x24, 0x23 } };
static const GUID kQuality     = { 0xfcbf57a3, 0x7ea5, 0x4b0c, { 0x96, 0x44, 0x69, 0xb4, 0x0c, 0x39, 0xc3, 0x91 } };
static const GUID kGopSize     = { 0x95f31b26, 0x95a4, 0x41aa, { 0x93, 0x03, 0x24, 0x6a, 0x7f, 0xc6, 0xee, 0xf1 } };
static const GUID kMeanBitRate = { 0xf7222374, 0x2144, 0x4815, { 0xb5, 0x50, 0xa3, 0x7f, 0x8e, 0x12, 0xee, 0x52 } };
static const GUID kQualityVsSpeed = { 0x98332df8, 0x03cd, 0x476b, { 0x89, 0xfa, 0x3f, 0x9e, 0x44, 0x2d, 0xec, 0x9f } };

// Bits per pixel per frame: 1080p30 = ~25 / ~50 / ~100 Mbit/s. (The old "quality" rate mode let
// Windows' encoder drop to ~2.5 Mbit/s, which turned smooth background gradients into blocks.)
double VideoWriter::bitrateFor(int w, int h, double fps, int quality) {
    const double bpp = quality >= 2 ? 1.6 : quality == 1 ? 0.8 : 0.4;
    return std::min(240.0e6, std::max(6.0e6, w * (double)h * fps * bpp));
}
static const GUID kIIDCodecAPI = { 0x901db4c7, 0x31ce, 0x41a2, { 0x85, 0xdc, 0x8f, 0xa0, 0xbf, 0x41, 0xb8, 0xda } };

// HD colour tags, so players decode the colours the way they were encoded
static void tagHD(IMFMediaType* t) {
    t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
    t->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
    t->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
    t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
}

bool VideoWriter::open(const std::string& path, int width, int height, double fps, std::string& error, int quality) {
    close();
    m_w = width & ~1;
    m_h = height & ~1;
    if (m_w < 16 || m_h < 16) { error = "Video size is too small."; return false; }
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);   // same model the file dialogs use
    m_comInit = SUCCEEDED(hr);
    if (!g_mf.load() || FAILED(g_mf.Startup(MF_VERSION, MFSTARTUP_FULL))) { error = "Media Foundation isn't available on this Windows (N editions need the Media Feature Pack)."; close(); return false; }
    m_mfInit = true;

    IMFAttributes* attrs = nullptr;
    g_mf.CreateAttributes(&attrs, 1);
    attrs->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);   // Windows' own H.264 encoder: works on every GPU
    IMFSinkWriter* writer = nullptr;
    hr = g_mf.CreateSinkWriterFromURL(widen(path).c_str(), nullptr, attrs, &writer);
    attrs->Release();
    if (FAILED(hr)) { error = "Could not create the video file (is it open in another program?)."; close(); return false; }

    UINT32 num = (UINT32)(fps * 1000.0 + 0.5), den = 1000;
    UINT32 bitrate = (UINT32)bitrateFor(m_w, m_h, fps, quality);

    IMFMediaType* out = nullptr;
    g_mf.CreateMediaType(&out);
    out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    out->SetUINT32(MF_MT_AVG_BITRATE, bitrate);
    out->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
    tagHD(out);
    out->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeSize(out, MF_MT_FRAME_SIZE, m_w, m_h);
    MFSetAttributeRatio(out, MF_MT_FRAME_RATE, num, den);
    MFSetAttributeRatio(out, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    hr = writer->AddStream(out, &m_stream);
    out->Release();
    if (FAILED(hr)) { writer->Release(); error = "This PC has no H.264 video encoder available."; close(); return false; }

    IMFMediaType* in = nullptr;
    g_mf.CreateMediaType(&in);
    in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    // We convert to NV12 ourselves (HD colour matrix, chroma averaged over 2x2 pixels): Windows'
    // own RGB converter used the SD matrix and coarse chroma, which smeared lines and flat colours.
    in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    in->SetUINT32(MF_MT_DEFAULT_STRIDE, (UINT32)m_w);
    tagHD(in);
    MFSetAttributeSize(in, MF_MT_FRAME_SIZE, m_w, m_h);
    MFSetAttributeRatio(in, MF_MT_FRAME_RATE, num, den);
    MFSetAttributeRatio(in, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    hr = writer->SetInputMediaType(m_stream, in, nullptr);
    in->Release();
    if (SUCCEEDED(hr)) {   // quality-based rate control + a keyframe every second (best effort)
        ICodecAPI* api = nullptr;
        if (SUCCEEDED(writer->GetServiceForStream(m_stream, GUID_NULL, kIIDCodecAPI, (void**)&api)) && api) {
            VARIANT v; memset(&v, 0, sizeof(v));
            // A fixed average bitrate (VBR): the encoder can't starve flat areas like it did in quality mode
            v.vt = VT_UI4; v.ulVal = eAVEncCommonRateControlMode_UnconstrainedVBR;
            api->SetValue(&kRateControl, &v);
            v.vt = VT_UI4; v.ulVal = bitrate; api->SetValue(&kMeanBitRate, &v);
            v.vt = VT_UI4; v.ulVal = 100; api->SetValue(&kQualityVsSpeed, &v);   // best quality the encoder has
            v.vt = VT_UI4; v.ulVal = (ULONG)std::max(1.0, fps + 0.5); api->SetValue(&kGopSize, &v);
            api->Release();
        }
    }
    if (FAILED(hr) || FAILED(writer->BeginWriting())) { writer->Release(); error = "The video encoder rejected the frame format."; close(); return false; }

    m_writer = writer;
    m_frameDuration = (long long)(10000000.0 / fps + 0.5);   // 100 ns units
    m_time = 0;
    return true;
}

bool VideoWriter::writeFrame(const uint8_t* rgba, int srcWidth) {
    if (!m_writer) return false;
    IMFSinkWriter* writer = (IMFSinkWriter*)m_writer;
    const DWORD bytes = (DWORD)(m_w * m_h * 3 / 2);
    IMFMediaBuffer* buf = nullptr;
    if (FAILED(g_mf.CreateMemoryBuffer(bytes, &buf))) return false;
    BYTE* dst = nullptr;
    buf->Lock(&dst, nullptr, nullptr);
    // RGBA -> NV12, BT.709 limited range. Luma per pixel; chroma from the 2x2 average.
    BYTE* Y = dst;
    BYTE* UV = dst + (size_t)m_w * m_h;
    for (int y = 0; y < m_h; y++) {
        const uint8_t* s = rgba + (size_t)y * srcWidth * 4;
        BYTE* d = Y + (size_t)y * m_w;
        for (int x = 0; x < m_w; x++, s += 4) {
            // a fixed, faint dither (+-0.5 of a step): 8-bit gradients squeezed into video's 16-235 range
            // otherwise show steps. Fixed per pixel, so still backgrounds cost no extra bits.
            uint32_t hsh = (uint32_t)(x * 73856093u) ^ (uint32_t)(y * 19349663u);
            hsh = (hsh ^ (hsh >> 13)) * 0x5bd1e995u; hsh ^= hsh >> 15;
            const float dz = ((hsh & 255) + ((hsh >> 8) & 255)) * (1.0f / 510.0f) - 0.5f;   // triangular, -0.5..0.5
            d[x] = (BYTE)std::clamp((int)(16.5f + dz + (0.2126f * s[0] + 0.7152f * s[1] + 0.0722f * s[2]) * (219.0f / 255.0f)), 0, 255);
        }
    }
    for (int y = 0; y < m_h; y += 2) {
        const uint8_t* r0 = rgba + (size_t)y * srcWidth * 4;
        const uint8_t* r1 = rgba + (size_t)std::min(y + 1, m_h - 1) * srcWidth * 4;
        BYTE* d = UV + (size_t)(y / 2) * m_w;
        for (int x = 0; x < m_w; x += 2) {
            float R = (r0[x * 4] + r0[x * 4 + 4] + r1[x * 4] + r1[x * 4 + 4]) * (0.25f / 255.0f);
            float G = (r0[x * 4 + 1] + r0[x * 4 + 5] + r1[x * 4 + 1] + r1[x * 4 + 5]) * (0.25f / 255.0f);
            float B = (r0[x * 4 + 2] + r0[x * 4 + 6] + r1[x * 4 + 2] + r1[x * 4 + 6]) * (0.25f / 255.0f);
            float L = 0.2126f * R + 0.7152f * G + 0.0722f * B;
            d[x]     = (BYTE)std::clamp((int)(128.5f + 224.0f * (B - L) / 1.8556f), 0, 255);
            d[x + 1] = (BYTE)std::clamp((int)(128.5f + 224.0f * (R - L) / 1.5748f), 0, 255);
        }
    }
    buf->Unlock();
    buf->SetCurrentLength(bytes);
    IMFSample* sample = nullptr;
    g_mf.CreateSample(&sample);
    sample->AddBuffer(buf);
    sample->SetSampleTime(m_time);
    sample->SetSampleDuration(m_frameDuration);
    HRESULT hr = writer->WriteSample(m_stream, sample);
    sample->Release();
    buf->Release();
    m_time += m_frameDuration;
    return SUCCEEDED(hr);
}

bool VideoWriter::close() {
    bool ok = true;
    if (m_writer) {
        IMFSinkWriter* writer = (IMFSinkWriter*)m_writer;
        ok = SUCCEEDED(writer->Finalize());
        writer->Release();
        m_writer = nullptr;
    }
    if (m_mfInit) { g_mf.Shutdown(); m_mfInit = false; }
    if (m_comInit) { CoUninitialize(); m_comInit = false; }
    return ok;
}
