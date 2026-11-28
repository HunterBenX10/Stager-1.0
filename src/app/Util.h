#pragma once
// String, path and small math helpers.

std::string toUtf8(const std::wstring& w);
std::wstring toWide(const std::string& s);
std::string exeDirectory();
bool isPortable();
std::string userDataDirectory();
std::string defaultRenderFolder();
std::string openFileDialog(HWND owner, const wchar_t* filter = L"3D files (*.fbx;*.obj)\0*.fbx;*.obj\0All files\0*.*\0");
std::string saveFileDialog(HWND owner, const wchar_t* filter, const wchar_t* defExt, const std::string& suggested);
std::string pickFolderDialog(HWND owner, const std::string& start);
std::string openImageDialog(HWND owner);
std::string stemName(const std::string& file);
Mat4 rotationY(float degrees);
Mat4 translation(const Vec3& t);
