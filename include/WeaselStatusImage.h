#pragma once

#include <windows.h>
#include <gdiplus.h>
#include <string>
#pragma comment(lib, "gdiplus.lib")

namespace weasel {
// Return an owned icon for either format accepted by the settings picker.
// Only start GDI+ for a PNG, and never from DllMain.
inline HICON LoadStatusImage(const std::wstring& path, int width, int height) {
  if (path.empty())
    return nullptr;
  if (path.size() < 4 || _wcsicmp(path.c_str() + path.size() - 4, L".png"))
    return reinterpret_cast<HICON>(LoadImageW(nullptr, path.c_str(), IMAGE_ICON,
                                              width, height, LR_LOADFROMFILE));
  Gdiplus::GdiplusStartupInput options;
  ULONG_PTR token = 0;
  if (Gdiplus::GdiplusStartup(&token, &options, nullptr) != Gdiplus::Ok)
    return nullptr;
  HICON icon = nullptr;
  {
    Gdiplus::Bitmap image(path.c_str());
    if (image.GetLastStatus() == Gdiplus::Ok)
      image.GetHICON(&icon);
  }
  Gdiplus::GdiplusShutdown(token);
  return icon;
}
}  // namespace weasel
