// stb_impl.cpp - compiles the single-header stb libraries once.
#if defined(_WIN32)
#define STBI_WINDOWS_UTF8   // allow UTF-8 paths (e.g. folders with accents)
#define STBIW_WINDOWS_UTF8
#endif
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
// HDR loading is used for HDRI skies (stbi_loadf)
#include "stb_image.h"
#include "stb_image_write.h"
