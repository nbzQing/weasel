#include "stdafx.h"
#include <WeaselUI.h>
#include "NativeCandidateAcrylic.h"
#include "WeaselPanel.h"

#include <CandidateFirstPosition.h>

using namespace weasel;

class weasel::UIImpl {
 public:
  WeaselPanel panel;

  UIImpl(weasel::UI& ui) : panel(ui), shown(false) {}
  ~UIImpl() {}
  void Refresh() {
    if (!panel.IsWindow())
      return;
    if (timer) {
      Hide();
      KillTimer(panel.m_hWnd, AUTOHIDE_TIMER);
      timer = 0;
    }
    panel.Refresh();
  }
  void Show();
  void Hide();
  void ShowWithTimeout(size_t millisec);
  bool IsShown() const { return shown; }
  void ReloadUserSettings() {
    if (panel.IsWindow())
      panel.ReloadUserSettings();
  }

  static VOID CALLBACK OnTimer(_In_ HWND hwnd,
                               _In_ UINT uMsg,
                               _In_ UINT_PTR idEvent,
                               _In_ DWORD dwTime);
  static const int AUTOHIDE_TIMER = 20121220;
  static UINT_PTR timer;
  bool shown;
  bool showPending = false;
  CandidateFirstPosition firstCompositionPosition;
  void ClearFirstCompositionPosition() {
    if (panel.IsWindow() && firstCompositionPosition.waitingForLayout)
      panel.KillTimer(WeaselPanel::kFirstPositionTimer);
    firstCompositionPosition = {};
  }
};

UINT_PTR UIImpl::timer = 0;

UI::UI() : pimpl_(nullptr), in_server_(false) {
  PrepareCandidateAcrylic();
}

NativeCandidateAcrylic* UI::PrepareCandidateAcrylic() {
  const bool enabled =
      UserSettingsStore().ReadBool(kAcrylicEnabledSetting, true);
  if (!enabled) {
    acrylicPreparationAttempted_ = false;
    return nullptr;
  }
  if (!acrylic_ && !acrylicPreparationAttempted_) {
    acrylicPreparationAttempted_ = true;
    const auto material = AcrylicMaterialSettings::Load(UserSettingsStore());
    acrylic_ = NativeCandidateAcrylic::Prepare(material.BlurAmount());
  }
  return acrylic_.get();
}

UI::~UI() {
  if (pimpl_)
    Destroy(true);
}

void UIImpl::Show() {
  if (!panel.IsWindow())
    return;
  if (panel.NeedsCompositionPosition()) {
    if (!firstCompositionPosition.rect ||
        firstCompositionPosition.waitingForLayout) {
      showPending = true;
      return;
    }
    const RECT position = *firstCompositionPosition.rect;
    ClearFirstCompositionPosition();
    showPending = false;
    panel.PositionFirstCompositionFrame(position);
  }
  panel.ShowWindow(SW_SHOWNA);
  shown = true;
  if (timer) {
    KillTimer(panel.m_hWnd, AUTOHIDE_TIMER);
    timer = 0;
  }
}

void UIImpl::Hide() {
  showPending = false;
  if (firstCompositionPosition.waitingForLayout)
    ClearFirstCompositionPosition();
  if (!panel.IsWindow())
    return;
  panel.ShowWindow(SW_HIDE);
  shown = false;
  if (timer) {
    KillTimer(panel.m_hWnd, AUTOHIDE_TIMER);
    timer = 0;
  }
}

void UIImpl::ShowWithTimeout(size_t millisec) {
  if (!panel.IsWindow())
    return;
  DLOG(INFO) << "ShowWithTimeout: " << millisec;
  panel.ShowWindow(SW_SHOWNA);
  shown = true;
  SetTimer(panel.m_hWnd, AUTOHIDE_TIMER, static_cast<UINT>(millisec),
           &UIImpl::OnTimer);
  timer = UINT_PTR(this);
}
VOID CALLBACK UIImpl::OnTimer(_In_ HWND hwnd,
                              _In_ UINT uMsg,
                              _In_ UINT_PTR idEvent,
                              _In_ DWORD dwTime) {
  DLOG(INFO) << "OnTimer:";
  KillTimer(hwnd, idEvent);
  UIImpl* self = (UIImpl*)timer;
  timer = 0;
  if (self) {
    self->Hide();
    self->shown = false;
  }
}

bool UI::Create(HWND parent, bool needsCompositionPosition) {
  DWORD style =
      WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT;
  if (PrepareCandidateAcrylic())
    style |= WS_EX_NOREDIRECTIONBITMAP;
  if (!pimpl_)
    pimpl_ = new UIImpl(*this);
  if (!pimpl_)
    return false;

  pimpl_->shown = false;
  pimpl_->showPending = false;
  pimpl_->ClearFirstCompositionPosition();
  pimpl_->panel.SetNeedsCompositionPosition(needsCompositionPosition);
  pimpl_->panel.Create(parent, 0, 0, WS_POPUP, style, 0U, 0);
  return true;
}

void UI::Destroy(bool full) {
  if (pimpl_) {
    pimpl_->ClearFirstCompositionPosition();
    // destroy panel
    if (pimpl_->panel.IsWindow()) {
      pimpl_->panel.DestroyWindow();
    }
    if (full) {
      delete pimpl_;
      pimpl_ = 0;
      pDWR.reset();
    }
  }
}

bool UI::GetIsReposition() {
  if (pimpl_)
    return pimpl_->panel.GetIsReposition();
  else
    return false;
}

void UI::Show() {
  if (pimpl_) {
    pimpl_->Show();
  }
}

void UI::Hide() {
  if (pimpl_) {
    pimpl_->Hide();
  }
}

void UI::ShowWithTimeout(size_t millisec) {
  if (pimpl_) {
    pimpl_->ShowWithTimeout(millisec);
  }
}

bool UI::IsCountingDown() const {
  return pimpl_ && pimpl_->timer != 0;
}

bool UI::IsShown() const {
  return pimpl_ && pimpl_->IsShown();
}

bool UI::NeedsCompositionPosition() const {
  return pimpl_ && pimpl_->panel.IsWindow() &&
         pimpl_->panel.NeedsCompositionPosition();
}

void UI::Refresh() {
  if (pimpl_) {
    pimpl_->Refresh();
  }
}

void UI::ReloadUserSettings() {
  if (pimpl_)
    pimpl_->ReloadUserSettings();
}

void UI::OnFirstPositionTimeout() {
  if (!pimpl_ || !pimpl_->firstCompositionPosition.waitingForLayout)
    return;
  pimpl_->firstCompositionPosition.waitingForLayout = false;
  if (pimpl_->showPending)
    pimpl_->Show();
}

void UI::UpdateInputPosition(const RECT& rc,
                             bool fromComposition,
                             bool firstFrameConflict) {
  if (!pimpl_ || !pimpl_->panel.IsWindow())
    return;
  if (pimpl_->panel.NeedsCompositionPosition()) {
    if (fromComposition) {
      auto& first = pimpl_->firstCompositionPosition;
      const bool wasWaiting = first.waitingForLayout;
      first.Update(rc, firstFrameConflict);
      if (first.waitingForLayout) {
        // Repeated stale extents must not restart the fallback timeout.
        if (wasWaiting)
          return;
        constexpr UINT kLayoutWaitMs = 32;
        if (pimpl_->panel.SetTimer(WeaselPanel::kFirstPositionTimer,
                                   kLayoutWaitMs))
          return;
        first.waitingForLayout = false;
      } else if (wasWaiting) {
        pimpl_->panel.KillTimer(WeaselPanel::kFirstPositionTimer);
      }
      if (pimpl_->showPending)
        pimpl_->Show();
    }
    return;
  }
  pimpl_->panel.MoveTo(rc);
}

void UI::Update(const Context& ctx, const Status& status) {
  if (ctx_ == ctx && status_ == status)
    return;
  ctx_ = ctx;
  status_ = status;
  // A lone multi-line candidate (for example a statistics report) needs its
  // full text so the layout can measure and grow to every line.
  const bool single_multiline_candidate =
      ctx_.cinfo.candies.size() == 1 &&
      ctx_.cinfo.candies.front().str.find_first_of(L"\r\n") !=
          std::wstring::npos;
  if (style_.candidate_abbreviate_length > 0 && !single_multiline_candidate) {
    for (auto& c : ctx_.cinfo.candies) {
      if (c.str.length() > (size_t)style_.candidate_abbreviate_length) {
        c.str =
            c.str.substr(0, (size_t)style_.candidate_abbreviate_length - 1) +
            L"..." + c.str.substr(c.str.length() - 1);
      }
    }
  }
  Refresh();
}
