#pragma once

#include <windows.h>
#include <map>
#include <vector>
#include <cstring>

// These are PMv1 child dialogs in a shared, non-dialog host.  They don't
// receive a top-level WM_DPICHANGED. Keep their HWNDs and unsaved edits alive.
class SettingsHostDpi {
  struct Item {
    HWND parent{};
    RECT base{}, last{};
    UINT dpi{};
    LOGFONTW font{};
    HFONT last_font{};
    UINT font_dpi{};
    int list_height{}, field_height{};
    std::vector<BYTE> region;
  };
  std::map<HWND, Item> items_;
  std::vector<std::pair<LOGFONTW, HFONT>> fonts_;
  HFONT Font(const LOGFONTW& lf) {
    for (const auto& pair : fonts_)
      if (!std::memcmp(&pair.first, &lf, sizeof(lf)))
        return pair.second;
    auto font = ::CreateFontIndirectW(&lf);
    if (font)
      fonts_.emplace_back(lf, font);
    return font;
  }
  UINT current_ = 0;
  bool resizing_ = false;
  static constexpr UINT kFlags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW;

  static RECT Bounds(HWND w, HWND parent) {
    RECT r{};
    ::GetWindowRect(w, &r);
    ::MapWindowPoints(nullptr, parent, reinterpret_cast<POINT*>(&r), 2);
    return r;
  }

  void Scale(HWND w, UINT from, UINT to, bool page) {
    HWND parent = ::GetParent(w);
    auto& item = items_[w];
    RECT r = Bounds(w, parent);
    wchar_t name[32]{};
    ::GetClassNameW(w, name, 32);
    const bool combo = !lstrcmpiW(name, L"ComboBox");
    const bool list = !lstrcmpiW(name, L"ListBox");
    if (!item.dpi || item.parent != parent || !::EqualRect(&item.last, &r)) {
      // A page may move controls at runtime, e.g. expanding the sidebar.
      item.parent = parent;
      item.base = r;
      item.dpi = from;
      if (combo) {
        item.list_height = int(::SendMessageW(w, CB_GETITEMHEIGHT, 0, 0));
        item.field_height = int(::SendMessageW(w, CB_GETITEMHEIGHT, -1, 0));
      } else if (list) {
        item.list_height = int(::SendMessageW(w, LB_GETITEMHEIGHT, 0, 0));
      }
      item.region.clear();
      if (HRGN region = ::CreateRectRgn(0, 0, 0, 0)) {
        if (::GetWindowRgn(w, region) == COMPLEXREGION) {
          item.region.resize(::GetRegionData(region, 0, nullptr));
          if (!::GetRegionData(region, DWORD(item.region.size()),
                               reinterpret_cast<RGNDATA*>(item.region.data())))
            item.region.clear();
        }
        ::DeleteObject(region);
      }
    }
    HFONT f = reinterpret_cast<HFONT>(::SendMessageW(w, WM_GETFONT, 0, 0));
    if (f && f != item.last_font) {
      item.font_dpi = ::GetObjectW(f, sizeof(item.font), &item.font) ? from : 0;
    }
    if (f && item.font_dpi) {
      LOGFONTW lf = item.font;
      lf.lfHeight = ::MulDiv(lf.lfHeight, to, item.font_dpi);
      lf.lfWidth = ::MulDiv(lf.lfWidth, to, item.font_dpi);
      if (HFONT next = Font(lf)) {
        ::SendMessageW(w, WM_SETFONT, reinterpret_cast<WPARAM>(next), FALSE);
        item.last_font = next;
      }
    }
    auto px = [&](int v) { return ::MulDiv(v, to, item.dpi); };
    if (combo && item.field_height > 0)
      ::SendMessageW(w, CB_SETITEMHEIGHT, -1, px(item.field_height));
    if ((combo || list) && item.list_height > 0)
      ::SendMessageW(w, combo ? CB_SETITEMHEIGHT : LB_SETITEMHEIGHT, 0,
                     px(item.list_height));
    if (!page) {
      auto& b = item.base;
      ::SetWindowPos(w, nullptr, px(b.left), px(b.top),
                     px(b.right) - px(b.left), px(b.bottom) - px(b.top),
                     kFlags);
      if (!item.region.empty()) {
        const float factor = float(to) / item.dpi;
        XFORM matrix{factor, 0, 0, factor, 0, 0};
        HRGN region = ::ExtCreateRegion(
            &matrix, DWORD(item.region.size()),
            reinterpret_cast<const RGNDATA*>(item.region.data()));
        if (region && !::SetWindowRgn(w, region, FALSE))
          ::DeleteObject(region);
      }
    }
    item.last = Bounds(w, parent);
    // A native combo manages its own embedded edit and list windows.
    if (!combo) {
      for (HWND child = ::GetWindow(w, GW_CHILD); child;
           child = ::GetWindow(child, GW_HWNDNEXT))
        Scale(child, from, to, false);
    }
  }

 public:
  ~SettingsHostDpi() {
    for (const auto& f : fonts_)
      ::DeleteObject(f.second);
  }
  void Init(HWND host) { current_ = settings_navigation::WindowDpi(host); }

  void AddPage(HWND page) {
    // All hosted templates use a 9pt dialog font. PMv1 can create a new
    // dialog at system DPI even after the frame has moved to another screen.
    LOGFONTW lf{};
    auto font = reinterpret_cast<HFONT>(::SendMessageW(page, WM_GETFONT, 0, 0));
    HDC dc = ::GetDC(nullptr);
    UINT system = dc ? ::GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc)
      ::ReleaseDC(nullptr, dc);
    if (system == current_ || !::GetObjectW(font, sizeof(lf), &lf) ||
        abs(lf.lfHeight) != ::MulDiv(9, system, 72))
      return;
    RECT r{};
    ::GetWindowRect(page, &r);
    ::SetWindowPos(
        page, nullptr, 0, 0, ::MulDiv(r.right - r.left, current_, system),
        ::MulDiv(r.bottom - r.top, current_, system), kFlags | SWP_NOMOVE);
    Scale(page, system, current_, true);
  }

  void Change(HWND host, UINT dpi, const RECT& suggested) {
    if (!dpi || !current_ || resizing_ || current_ == dpi)
      return;
    resizing_ = true;
    const UINT from = current_;
    current_ = dpi;
    ::SetWindowPos(host, nullptr, suggested.left, suggested.top,
                   suggested.right - suggested.left,
                   suggested.bottom - suggested.top, kFlags);
    for (HWND page = ::GetWindow(host, GW_CHILD); page;
         page = ::GetWindow(page, GW_HWNDNEXT))
      Scale(page, from, dpi, true);
    ::RedrawWindow(host, nullptr, nullptr,
                   RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
    resizing_ = false;
  }
};
