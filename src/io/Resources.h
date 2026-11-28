#pragma once
// Resource IDs shared by app.rc and the code that loads them.
#define IDR_ICONS_PNG   201
#define IDR_LOGO_PNG    202
#define IDR_WEB_VIEWER  203

#ifndef RC_INVOKED
#include <string_view>
// Bytes of an RCDATA resource embedded in the executable (empty if missing).
std::string_view loadResource(int id);
#endif
