#pragma once
// Resource IDs shared by app.rc and the code that loads them.
#define IDR_ICONS_PNG   201
#define IDR_LOGO_PNG    202
#define IDR_WEB_VIEWER  203
#define IDR_SPLASH_PNG  204   // the splash screen's banner (splash.png next to the exe replaces it)
#define IDR_LOGO_BANNER 206   // the logo cropped tight, beside the banner title
#define IDR_CR_PY       207   // the Unreal Control Rig builder script (File > Export > Unreal Control Rig)
#define IDR_FONT_TITLE  205   // Poppins ExtraBold (SIL Open Font License, assets/Poppins-OFL.txt): the banner title

#ifndef RC_INVOKED
#include <string_view>
// Bytes of an RCDATA resource embedded in the executable (empty if missing).
std::string_view loadResource(int id);
#endif
