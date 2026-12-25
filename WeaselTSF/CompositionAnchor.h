#pragma once
#include <windows.h>

namespace weasel {

// An edit session can be called in a different DPI context from its editor.
// Use the editor's per-monitor coordinates for the handoff to the panel.
// Leave legacy applications and older systems alone.
class EditorDpiScope {
 public:
  explicit EditorDpiScope(HWND editor) {
    if (!editor)
      return;
    static const auto user = GetModuleHandleW(L"user32.dll");
    static const auto context =
        reinterpret_cast<DPI_AWARENESS_CONTEXT(WINAPI*)(HWND)>(
            GetProcAddress(user, "GetWindowDpiAwarenessContext"));
    static const auto awareness =
        reinterpret_cast<DPI_AWARENESS(WINAPI*)(DPI_AWARENESS_CONTEXT)>(
            GetProcAddress(user, "GetAwarenessFromDpiAwarenessContext"));
    static const auto change = reinterpret_cast<Setter>(
        GetProcAddress(user, "SetThreadDpiAwarenessContext"));
    if (!context || !awareness || !change)
      return;
    const auto dpi = context(editor);
    if (awareness(dpi) == DPI_AWARENESS_PER_MONITOR_AWARE) {
      restore_ = change;
      old_ = change(dpi);
    }
  }
  ~EditorDpiScope() {
    if (old_)
      restore_(old_);
  }

 private:
  using Setter = DPI_AWARENESS_CONTEXT(WINAPI*)(DPI_AWARENESS_CONTEXT);
  Setter restore_ = nullptr;
  DPI_AWARENESS_CONTEXT old_ = nullptr;
};

// State belongs to one TSF composition. A system caret moves as preedit
// grows, but the composition start stays at its original column.
struct CompositionAnchor {
  HWND owner = nullptr;
  POINT start{};

  void Resolve(HWND editor, RECT& extent) {
    GUITHREADINFO info{sizeof(info)};
    if (!editor || !GetGUIThreadInfo(GetCurrentThreadId(), &info) ||
        info.hwndFocus != editor || !info.hwndCaret ||
        (editor != info.hwndCaret && !IsChild(editor, info.hwndCaret)) ||
        GetAncestor(editor, GA_ROOT) != GetForegroundWindow())
      return;
    const HWND caret = info.hwndCaret;
    RECT client{};
    POINT local{extent.left, extent.top};
    const RECT& cursor = info.rcCaret;
    if (cursor.bottom <= cursor.top || !GetClientRect(caret, &client) ||
        !ScreenToClient(caret, &local) || cursor.left < client.left ||
        cursor.left > client.right || cursor.bottom <= client.top ||
        cursor.top >= client.bottom)
      return;

    // Trust the TSF composition start whenever it belongs to this editor.
    if (local.x >= client.left && local.x <= client.right &&
        local.y >= client.top && local.y < client.bottom) {
      owner = caret;
      start = local;
      return;
    }
    // rcCaret is relative to hwndCaret, not to the top-level application.
    if (owner != caret || start.y < cursor.top || start.y >= cursor.bottom ||
        start.x < client.left || start.x > client.right) {
      owner = caret;
      start = {cursor.left, cursor.top};
    }
    POINT top{start.x, cursor.top};
    POINT bottom{start.x, cursor.bottom};
    if (ClientToScreen(caret, &top) && ClientToScreen(caret, &bottom))
      extent = {top.x, top.y, bottom.x, bottom.y};
  }
};

}  // namespace weasel
