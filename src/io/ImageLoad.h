#pragma once
// Image files to 8-bit RGBA. stb_image first (PNG, JPG, TGA, BMP, PSD, HDR); anything it can't read goes to the
// Windows Imaging Component, which reads TIFF (8/16-bit, layered or not), DDS, JPEG XR and - where the codec is
// installed - HEIF / WebP. The pixels come back from malloc: free them with stbi_image_free (or free).
#include <cstddef>
#include <string>

unsigned char* loadImageRGBA(const std::string& path, int* w, int* h);
unsigned char* loadImageRGBAFromMemory(const void* data, size_t size, int* w, int* h);
