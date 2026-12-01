#include "stdafx.h"
#include "WeaselDeployer.h"
#include "UIStyleSettingsDialog.h"
#include "Configurator.h"
#include "AppearancePreview.h"
#include "AppearancePreviewCache.h"
#include "SettingsPerformance.h"
#include "PaletteDisplayOrder.h"
#include <WeaselUtility.h>
#include <WeaselUserSettings.h>
#include <numeric>

namespace {
constexpr int kSettingsColumnWidthDlu = 318;
constexpr int kColumnGapDlu = 12;
constexpr int kSettingsCardRightDlu =
    settings_navigation::kPageInsetDlu + kSettingsColumnWidthDlu;
constexpr int kPreviewColumnLeftDlu = settings_navigation::kPageInsetDlu +
                                      kSettingsColumnWidthDlu + kColumnGapDlu;
constexpr int kPreviewColumnWidthDlu = settings_navigation::kPageBodyWidthDlu -
                                       kSettingsColumnWidthDlu - kColumnGapDlu;
constexpr int kAppearanceHeaderCardHeightDlu = 26;
constexpr int kThemeCardTopDlu = settings_navigation::kFirstCardTopDlu +
                                 kAppearanceHeaderCardHeightDlu +
                                 settings_navigation::kCardGapDlu;
constexpr int kPaletteCardTopDlu = kThemeCardTopDlu +
                                   kAppearanceHeaderCardHeightDlu +
                                   settings_navigation::kCardGapDlu;
constexpr int kPaletteCardHeightDlu =
    settings_navigation::kPageCardsBottomDlu - kPaletteCardTopDlu;

HWND CreateControl(HWND dialog,
                   const wchar_t* class_name,
                   const std::wstring& text,
                   DWORD style,
                   WORD id) {
  return settings_navigation::Create(dialog, class_name, text, style, id, 0, 0,
                                     1, 1);
}

void EnsureAppearanceControls(HWND dialog) {
  if (!::GetDlgItem(dialog, IDC_APPEARANCE_ACRYLIC_CARD))
    CreateControl(dialog, L"STATIC", L"", SS_OWNERDRAW | WS_CLIPSIBLINGS,
                  IDC_APPEARANCE_ACRYLIC_CARD);
  if (!::GetDlgItem(dialog, IDC_APPEARANCE_THEME_CARD))
    CreateControl(dialog, L"STATIC", L"", SS_OWNERDRAW | WS_CLIPSIBLINGS,
                  IDC_APPEARANCE_THEME_CARD);
  if (!::GetDlgItem(dialog, IDC_APPEARANCE_CARD))
    CreateControl(dialog, L"STATIC", L"", SS_OWNERDRAW | WS_CLIPSIBLINGS,
                  IDC_APPEARANCE_CARD);
  if (!::GetDlgItem(dialog, IDC_APPEARANCE_ACRYLIC_LABEL))
    CreateControl(dialog, L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE,
                  IDC_APPEARANCE_ACRYLIC_LABEL);
  if (!::GetDlgItem(dialog, IDC_ACRYLIC_ADJUST))
    CreateControl(dialog, L"BUTTON",
                  settings_navigation::LocalText(L"调整磨砂…", L"調整毛玻璃…",
                                                 L"Adjust acrylic…"),
                  BS_PUSHBUTTON | WS_TABSTOP, IDC_ACRYLIC_ADJUST);
  if (!::GetDlgItem(dialog, IDC_APPEARANCE_ACRYLIC_STATE))
    CreateControl(dialog, L"STATIC", L"", SS_RIGHT | SS_CENTERIMAGE,
                  IDC_APPEARANCE_ACRYLIC_STATE);
  if (!::GetDlgItem(dialog, IDC_APPEARANCE_THEME_LABEL))
    CreateControl(dialog, L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE,
                  IDC_APPEARANCE_THEME_LABEL);
  if (!::GetDlgItem(dialog, IDC_APPEARANCE_THEME_MODE))
    CreateControl(dialog, L"COMBOBOX", L"",
                  CBS_DROPDOWNLIST | CBS_OWNERDRAWVARIABLE | CBS_HASSTRINGS |
                      WS_VSCROLL | WS_TABSTOP,
                  IDC_APPEARANCE_THEME_MODE);
  if (!::GetDlgItem(dialog, IDC_PALETTE_SCHEME_TAB))
    CreateControl(dialog, L"BUTTON", L"方案选择",
                  BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP,
                  IDC_PALETTE_SCHEME_TAB);
  if (!::GetDlgItem(dialog, IDC_CUSTOM_PALETTE_TOGGLE))
    CreateControl(dialog, L"BUTTON", L"自定义颜色",
                  BS_AUTORADIOBUTTON | WS_TABSTOP, IDC_CUSTOM_PALETTE_TOGGLE);
}

class AcrylicMaterialDialog : public CDialogImpl<AcrylicMaterialDialog> {
 public:
  enum { IDD = IDD_ACRYLIC_MATERIAL };

  explicit AcrylicMaterialDialog(weasel::AcrylicMaterialSettings material)
      : material_(material) {}
  weasel::AcrylicMaterialSettings material() const { return material_; }

  BEGIN_MSG_MAP(AcrylicMaterialDialog)
  MESSAGE_HANDLER(WM_INITDIALOG, OnInit)
  MESSAGE_HANDLER(WM_HSCROLL, OnScroll)
  MESSAGE_HANDLER(WM_CTLCOLORDLG, OnColor)
  MESSAGE_HANDLER(WM_CTLCOLORSTATIC, OnColor)
  COMMAND_ID_HANDLER(IDC_ACRYLIC_RESTORE, OnRestore)
  COMMAND_ID_HANDLER(IDOK, OnClose)
  COMMAND_ID_HANDLER(IDCANCEL, OnClose)
  END_MSG_MAP()

 private:
  LRESULT OnInit(UINT, WPARAM, LPARAM, BOOL&) {
    using settings_navigation::LocalText;
    SetWindowTextW(
        LocalText(L"调整磨砂", L"調整毛玻璃", L"Acrylic effect").c_str());
    SetDlgItemTextW(
        IDC_ACRYLIC_BLUR_LABEL,
        LocalText(L"模糊程度", L"模糊程度", L"Blur amount").c_str());
    SetDlgItemTextW(
        IDC_ACRYLIC_TINT_LABEL,
        LocalText(L"底色浓度", L"底色濃度", L"Tint opacity").c_str());
    SetDlgItemTextW(
        IDC_ACRYLIC_RESTORE,
        LocalText(L"恢复默认", L"還原預設", L"Restore defaults").c_str());
    SetDlgItemTextW(IDCANCEL, LocalText(L"取消", L"取消", L"Cancel").c_str());
    SetDlgItemTextW(IDOK, LocalText(L"确定", L"確定", L"OK").c_str());
    for (WORD id : {IDC_ACRYLIC_RESTORE, IDCANCEL, IDOK})
      settings_navigation::StyleActionButton(m_hWnd, id);
    for (WORD id : {IDC_ACRYLIC_BLUR, IDC_ACRYLIC_TINT}) {
      SendDlgItemMessage(
          id, TBM_SETRANGE, TRUE,
          MAKELPARAM(0, weasel::AcrylicMaterialSettings::kMaxPercent));
      SendDlgItemMessage(id, TBM_SETPAGESIZE, 0, 10);
      settings_theme::ApplyNative(GetDlgItem(id));
    }
    Sync();
    return TRUE;
  }

  LRESULT OnColor(UINT, WPARAM dc, LPARAM, BOOL&) {
    const HDC context = reinterpret_cast<HDC>(dc);
    ::SetTextColor(context, settings_theme::GetColor(COLOR_WINDOWTEXT));
    ::SetBkMode(context, TRANSPARENT);
    return reinterpret_cast<LRESULT>(settings_theme::GetBrush(COLOR_WINDOW));
  }

  LRESULT OnScroll(UINT, WPARAM, LPARAM, BOOL&) {
    material_.blur =
        static_cast<DWORD>(SendDlgItemMessage(IDC_ACRYLIC_BLUR, TBM_GETPOS));
    material_.tint =
        static_cast<DWORD>(SendDlgItemMessage(IDC_ACRYLIC_TINT, TBM_GETPOS));
    ShowPercentages();
    return 0;
  }

  LRESULT OnRestore(WORD, WORD, HWND, BOOL&) {
    material_ = {};
    Sync();
    return 0;
  }

  LRESULT OnClose(WORD, WORD id, HWND, BOOL&) {
    EndDialog(id);
    return 0;
  }

  void Sync() {
    SendDlgItemMessage(IDC_ACRYLIC_BLUR, TBM_SETPOS, TRUE, material_.blur);
    SendDlgItemMessage(IDC_ACRYLIC_TINT, TBM_SETPOS, TRUE, material_.tint);
    ShowPercentages();
  }

  void ShowPercentages() {
    SetDlgItemTextW(IDC_ACRYLIC_BLUR_VALUE,
                    (std::to_wstring(material_.blur) + L"%").c_str());
    SetDlgItemTextW(IDC_ACRYLIC_TINT_VALUE,
                    (std::to_wstring(material_.tint) + L"%").c_str());
  }

  weasel::AcrylicMaterialSettings material_;
};

void LayoutAppearancePage(HWND dialog) {
  using settings_navigation::MoveControl;
  MoveControl(dialog, IDC_RESTORE_APPEARANCE,
              settings_navigation::kBottomActionLeftDlu,
              settings_navigation::kBottomActionTopDlu,
              settings_navigation::kActionButtonWidthDlu,
              settings_navigation::kButtonHeightDlu);
  MoveControl(dialog, IDC_APPEARANCE_ACRYLIC_CARD,
              settings_navigation::kPageInsetDlu,
              settings_navigation::kFirstCardTopDlu, kSettingsColumnWidthDlu,
              kAppearanceHeaderCardHeightDlu);
  MoveControl(dialog, IDC_APPEARANCE_THEME_CARD,
              settings_navigation::kPageInsetDlu, kThemeCardTopDlu,
              kSettingsColumnWidthDlu, kAppearanceHeaderCardHeightDlu);
  MoveControl(dialog, IDC_APPEARANCE_CARD, settings_navigation::kPageInsetDlu,
              kPaletteCardTopDlu, kSettingsColumnWidthDlu,
              kPaletteCardHeightDlu);
  MoveControl(dialog, IDC_APPEARANCE_ACRYLIC_LABEL, 26, 21, 116, 12);
  MoveControl(dialog, IDC_ACRYLIC_ADJUST, kSettingsCardRightDlu - 145, 18, 86,
              18);
  MoveControl(dialog, IDC_APPEARANCE_ACRYLIC_STATE, kSettingsCardRightDlu - 52,
              21, 18, 12);
  MoveControl(dialog, IDC_ACRYLIC_ENABLED, kSettingsCardRightDlu - 30, 19, 20,
              16);
  MoveControl(dialog, IDC_APPEARANCE_THEME_LABEL, 26, 53, 70, 12);
  MoveControl(dialog, IDC_APPEARANCE_THEME_MODE, kSettingsCardRightDlu - 98, 50,
              88, 80);
  MoveControl(dialog, IDC_LIGHT_LABEL, 26, 177, 46, 12);
  MoveControl(dialog, IDC_DARK_LABEL, 26, 208, 46, 12);
  MoveControl(dialog, IDC_COLOR_FAMILY, kSettingsCardRightDlu - 134, 174, 124,
              100);
  MoveControl(dialog, IDC_COLOR_LIGHT, kSettingsCardRightDlu - 134, 174, 124,
              100);
  MoveControl(dialog, IDC_COLOR_DARK, kSettingsCardRightDlu - 134, 205, 124,
              100);
  MoveControl(dialog, IDC_SELECTION_HINT, 26, 228, kSettingsCardRightDlu - 36,
              18);
  MoveControl(dialog, IDC_PREVIEW_LIGHT, kPreviewColumnLeftDlu,
              settings_navigation::kFirstCardTopDlu, kPreviewColumnWidthDlu,
              113);
  MoveControl(dialog, IDC_PREVIEW_DARK, kPreviewColumnLeftDlu, 135,
              kPreviewColumnWidthDlu, 113);
}

void AlignPaletteControls(HWND dialog, HWND editor) {
  RECT area{};
  if (!editor || !::GetWindowRect(editor, &area))
    return;
  ::MapWindowPoints(HWND_DESKTOP, dialog, reinterpret_cast<POINT*>(&area), 2);
  HDC dc = ::GetDC(dialog);
  const int dpi = dc ? ::GetDeviceCaps(dc, LOGPIXELSX) : 96;
  if (dc)
    ::ReleaseDC(dialog, dc);
  const auto scale = [dpi](int value) { return ::MulDiv(value, dpi, 96); };
  constexpr UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
  ::SetWindowPos(::GetDlgItem(dialog, IDC_PALETTE_SCHEME_TAB), nullptr,
                 area.left, area.top, scale(81), scale(25), flags);
  ::SetWindowPos(::GetDlgItem(dialog, IDC_CUSTOM_PALETTE_TOGGLE), nullptr,
                 area.left + scale(81), area.top, scale(91), scale(25), flags);
  RECT paired_size{0, 0, 46, settings_navigation::kCompactToggleHeightDlu};
  ::MapDialogRect(dialog, &paired_size);
  ::SetWindowPos(::GetDlgItem(dialog, IDC_EDIT_GROUP), nullptr, area.left,
                 area.top + scale(37), paired_size.right, paired_size.bottom,
                 flags);
  ::SetWindowPos(::GetDlgItem(dialog, IDC_EDIT_SINGLE), nullptr,
                 area.left + paired_size.right, area.top + scale(37),
                 paired_size.right, paired_size.bottom, flags);
}
}  // namespace

CString UIStyleSettingsDialog::Text(UINT id) const {
  CString text;
  text.LoadString(id);
  return text;
}

LRESULT UIStyleSettingsDialog::OnInitDialog(UINT, WPARAM, LPARAM, BOOL&) {
  const auto started = settings_performance::Now();
  EnsureAppearanceControls(m_hWnd);
  LayoutAppearancePage(m_hWnd);
  Gdiplus::GdiplusStartupInput startup;
  if (Gdiplus::GdiplusStartup(&graphics_token_, &startup, nullptr) !=
          Gdiplus::Ok ||
      !settings_->LoadAppearance()) {
    MSG_BY_IDS(IDS_STR_SCHEME_SAVE_FAILED, IDS_STR_WEASEL,
               MB_OK | MB_ICONERROR);
    EndDialog(IDCANCEL);
    return settings_navigation::HostedPageInitResult();
  }
  const auto user_settings = weasel::UserSettings::Load();
  settings_performance::Record("appearance.config", started);
  draft_.Load(settings_->ActiveAppearance(), user_settings.acrylic,
              user_settings.appearance_theme_mode,
              user_settings.acrylic_material);
  single_.fill(user_settings.appearance_theme_mode !=
               weasel::AppearanceThemeMode::FollowSystem);
  ::SetDlgItemTextW(m_hWnd, IDC_RESTORE_APPEARANCE,
                    settings_navigation::LocalText(
                        L"恢复本页默认", L"還原本頁預設", L"Restore this page")
                        .c_str());
  ::SetDlgItemTextW(
      m_hWnd, IDC_APPEARANCE_ACRYLIC_LABEL,
      settings_navigation::LocalText(L"亚克力磨砂效果", L"壓克力毛玻璃效果",
                                     L"Acrylic effect")
          .c_str());
  ::SetDlgItemTextW(m_hWnd, IDC_APPEARANCE_THEME_LABEL,
                    settings_navigation::LocalText(L"界面模式", L"介面模式",
                                                   L"Interface mode")
                        .c_str());
  ::SetDlgItemTextW(m_hWnd, IDC_ACRYLIC_ENABLED, L"");
  ::SetDlgItemTextW(
      m_hWnd, IDC_EDIT_GROUP,
      settings_navigation::LocalText(L"成组设置", L"成組設定", L"Paired")
          .c_str());
  ::SetDlgItemTextW(
      m_hWnd, IDC_EDIT_SINGLE,
      settings_navigation::LocalText(L"单独设置", L"個別設定", L"Separate")
          .c_str());
  for (WORD id : {IDC_APPEARANCE_ACRYLIC_CARD, IDC_APPEARANCE_THEME_CARD,
                  IDC_APPEARANCE_CARD}) {
    settings_navigation::StyleCard(m_hWnd, id);
    ::SetWindowPos(::GetDlgItem(m_hWnd, id), HWND_BOTTOM, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  }
  settings_navigation::StyleActionButton(m_hWnd, IDC_RESTORE_APPEARANCE);
  settings_navigation::StyleActionButton(m_hWnd, IDC_ACRYLIC_ADJUST);
  settings_navigation::StyleSegmentedToggle(
      m_hWnd, IDC_PALETTE_SCHEME_TAB,
      settings_navigation::ToggleState::Segment::Left);
  settings_navigation::StyleSegmentedToggle(
      m_hWnd, IDC_CUSTOM_PALETTE_TOGGLE,
      settings_navigation::ToggleState::Segment::Right);
  settings_navigation::StyleSwitch(m_hWnd, IDC_ACRYLIC_ENABLED);
  settings_navigation::StyleSegmentedToggle(
      m_hWnd, IDC_EDIT_GROUP, settings_navigation::ToggleState::Segment::Left);
  settings_navigation::StyleSegmentedToggle(
      m_hWnd, IDC_EDIT_SINGLE,
      settings_navigation::ToggleState::Segment::Right);
  for (UINT id : {IDC_APPEARANCE_THEME_MODE, IDC_COLOR_FAMILY, IDC_COLOR_LIGHT,
                  IDC_COLOR_DARK})
    settings_navigation::StyleCombo(m_hWnd, id);
  for (WORD id : {IDC_PREVIEW_LIGHT, IDC_PREVIEW_DARK}) {
    LONG_PTR style = ::GetWindowLongPtrW(::GetDlgItem(m_hWnd, id), GWL_STYLE);
    ::SetWindowLongPtrW(::GetDlgItem(m_hWnd, id), GWL_STYLE,
                        style & ~static_cast<LONG_PTR>(WS_BORDER));
  }
  RECT unit{0, 0, 0, settings_navigation::kComboItemHeightDlu};
  MapDialogRect(&unit);
  item_height_ = unit.bottom;
  for (UINT id : {IDC_APPEARANCE_THEME_MODE, IDC_COLOR_FAMILY, IDC_COLOR_LIGHT,
                  IDC_COLOR_DARK})
    CComboBox(GetDlgItem(id)).SetItemHeight(-1, item_height_);
  RefreshMode();
  // Use the entire custom-color card below its border; the original scheme
  // selector keeps its released layout when this editor is hidden.
  RECT custom_bounds{20, kPaletteCardTopDlu + 5, kSettingsCardRightDlu - 6,
                     244};
  MapDialogRect(&custom_bounds);
  custom_palette_.Create(
      m_hWnd, settings_, GetFont(), custom_bounds,
      [this](size_t slot) { OnCustomPaletteChanged(slot); },
      [this](size_t slot, int role) { OnCustomRoleSelected(slot, role); },
      [this]() { OnCustomPaletteSourceSwitched(); });
  custom_palette_.SetMaterial(draft_.acrylic());
  custom_palette_base_colors_ = draft_.colors();
  custom_palette_.Load(draft_.colors());
  ShowCustomPalette(false);
  ready_ = true;
  settings_navigation::Install(
      m_hWnd, settings_navigation::Page::Appearance,
      {IDC_APPLY,
       IDCANCEL,
       WeaselDisplayUserDataPath().wstring(),
       {IDOK, IDC_APPEARANCE_TITLE, IDC_SETTINGS_DIVIDER, IDC_MATERIAL_HINT,
        IDC_EDITOR_HINT, IDC_PREVIEW_HINT, IDC_APPEARANCE_LIGHT_PREVIEW_LABEL,
        IDC_APPEARANCE_DARK_PREVIEW_LABEL}});
  RefreshPreview();
  settings_performance::Record("appearance.init", started);
  ::RedrawWindow(m_hWnd, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
  CenterWindow();
  return settings_navigation::HostedPageInitResult();
}

std::vector<UIStyleSettingsDialog::PaletteEntry>&
UIStyleSettingsDialog::Entries(UINT id) {
  if (id == IDC_APPEARANCE_THEME_MODE)
    return theme_modes_;
  return id == IDC_COLOR_FAMILY ? groups_ : singles_[id - IDC_COLOR_LIGHT];
}

void UIStyleSettingsDialog::AddEntry(CComboBox& combo, PaletteEntry entry) {
  auto& entries = Entries(combo.GetDlgCtrlID());
  // Insert the description first: CB_ADDSTRING may synchronously measure it.
  entries.push_back(entry);
  const int item = combo.AddString(entry.label);
  if (item >= 0)
    combo.SetItemHeight(item, item_height_ * (entry.heading ? 2 : 1));
}

void UIStyleSettingsDialog::FillGroups() {
  CComboBox combo(GetDlgItem(IDC_COLOR_FAMILY));
  combo.ResetContent();
  groups_.clear();
  const auto& groups = settings_->groups();
  int active = -1;
  for (size_t i = 0; i < groups.size(); ++i) {
    if (groups[i].light == draft_.current(false) &&
        groups[i].dark == draft_.current(true)) {
      active = static_cast<int>(i);
      break;
    }
  }
  int selected = 0;
  if (active < 0)
    AddEntry(combo, {Text(IDS_APPEARANCE_MIXED), -1});
  std::vector<size_t> order(groups.size());
  std::iota(order.begin(), order.end(), 0);
  std::stable_sort(order.begin(), order.end(), [&](size_t left, size_t right) {
    return palette_display::NameLess(
        u8tow(groups[left].name), groups[left].light, u8tow(groups[right].name),
        groups[right].light);
  });
  for (bool custom : {false, true}) {
    bool first = true;
    for (size_t i : order) {
      const auto& group = groups[i];
      if (group.custom != custom)
        continue;
      if (static_cast<int>(i) == active)
        selected = static_cast<int>(groups_.size());
      AddEntry(
          combo,
          {CString(u8tow(group.name).c_str()), static_cast<int>(i),
           first ? (custom ? IDS_APPEARANCE_CUSTOM : IDS_APPEARANCE_BASE) : 0});
      first = false;
    }
  }
  combo.SetCurSel(selected);
}

void UIStyleSettingsDialog::FillSingles() {
  for (int dark = 0; dark < 2; ++dark) {
    CComboBox combo(GetDlgItem(IDC_COLOR_LIGHT + dark));
    combo.ResetContent();
    singles_[dark].clear();
    int selected = -1;
    const auto current = draft_.current(dark != 0);
    std::vector<size_t> order(settings_->schemes().size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(
        order.begin(), order.end(), [&](size_t left, size_t right) {
          const auto& a = settings_->schemes()[left];
          const auto& b = settings_->schemes()[right];
          return palette_display::NameLess(u8tow(a.name), a.color_scheme_id,
                                           u8tow(b.name), b.color_scheme_id);
        });
    for (bool custom : {false, true}) {
      bool first = true;
      for (size_t i : order) {
        const auto& scheme = settings_->schemes()[i];
        const bool isCurrent = scheme.color_scheme_id == current;
        const bool matches =
            weasel::PaletteMatchesTheme(scheme.theme, dark != 0);
        if (scheme.custom != custom || (!matches && !isCurrent))
          continue;
        if (isCurrent)
          selected = static_cast<int>(singles_[dark].size());
        CString label(u8tow(scheme.name).c_str());
        if (!matches)
          label += Text(scheme.theme == weasel::PaletteTheme::Dark
                            ? IDS_PALETTE_CURRENT_DARK
                            : IDS_PALETTE_CURRENT_LIGHT);
        AddEntry(combo,
                 {label, static_cast<int>(i),
                  first ? (custom ? IDS_APPEARANCE_CUSTOM : IDS_APPEARANCE_BASE)
                        : 0});
        first = false;
      }
    }
    if (selected < 0) {
      selected = static_cast<int>(singles_[dark].size());
      CString label = current.empty()
                          ? Text(IDS_PALETTE_CHOOSE)
                          : CString(u8tow(weasel::PaletteId(current)).c_str()) +
                                Text(IDS_PALETTE_UNAVAILABLE);
      AddEntry(combo, {label, -1});
    }
    combo.SetCurSel(selected);
  }
}

void UIStyleSettingsDialog::FillThemeMode() {
  CComboBox combo(GetDlgItem(IDC_APPEARANCE_THEME_MODE));
  combo.ResetContent();
  theme_modes_.clear();
  const wchar_t* labels[][3] = {
      {L"跟随系统", L"跟隨系統", L"Follow system"},
      {L"始终浅色", L"始終淺色", L"Always light"},
      {L"始终深色", L"始終深色", L"Always dark"},
  };
  for (int index = 0; index < 3; ++index) {
    AddEntry(combo,
             {CString(settings_navigation::LocalText(
                          labels[index][0], labels[index][1], labels[index][2])
                          .c_str()),
              index});
  }
  combo.SetCurSel(static_cast<int>(draft_.theme_mode()));
}

void UIStyleSettingsDialog::RefreshMode(bool refresh_theme_mode) {
  ::EnableWindow(GetDlgItem(IDC_ACRYLIC_ADJUST), draft_.acrylic());
  CheckDlgButton(IDC_ACRYLIC_ENABLED,
                 draft_.acrylic() ? BST_CHECKED : BST_UNCHECKED);
  ::SetDlgItemTextW(
      m_hWnd, IDC_APPEARANCE_ACRYLIC_STATE,
      settings_navigation::LocalText(draft_.acrylic() ? L"开" : L"关",
                                     draft_.acrylic() ? L"開" : L"關",
                                     draft_.acrylic() ? L"On" : L"Off")
          .c_str());
  SetDlgItemText(IDC_MATERIAL_HINT,
                 Text(draft_.acrylic() ? IDS_APPEARANCE_ACRYLIC_HINT
                                       : IDS_APPEARANCE_NORMAL_HINT));
  SetDlgItemText(IDC_PREVIEW_HINT,
                 Text(draft_.acrylic() ? IDS_APPEARANCE_ACRYLIC_PREVIEW
                                       : IDS_APPEARANCE_NORMAL_PREVIEW));
  FillGroups();
  FillSingles();
  if (refresh_theme_mode)
    FillThemeMode();
  ShowEditor(single_[draft_.acrylic() ? 0 : 1]);
  if (custom_palette_.window()) {
    custom_palette_.SetMaterial(draft_.acrylic());
    ShowCustomPalette(custom_palette_visible_);
  }
  RefreshPreview();
}

void UIStyleSettingsDialog::ShowCustomPalette(bool custom) {
  if (!custom_palette_.window())
    return;
  AlignPaletteControls(m_hWnd, custom_palette_.window());
  if (!custom)
    custom_palette_.HidePicker();
  custom_palette_visible_ = custom;
  if (!custom) {
    ::KillTimer(m_hWnd, 1291);
    custom_hint_role_ = -1;
    custom_hint_started_ = 0;
  }
  ::SendDlgItemMessageW(m_hWnd, IDC_PALETTE_SCHEME_TAB, BM_SETCHECK,
                        custom ? BST_UNCHECKED : BST_CHECKED, 0);
  ::SendDlgItemMessageW(m_hWnd, IDC_CUSTOM_PALETTE_TOGGLE, BM_SETCHECK,
                        custom ? BST_CHECKED : BST_UNCHECKED, 0);
  if (custom) {
    for (UINT id :
         {IDC_EDIT_GROUP, IDC_EDIT_SINGLE, IDC_COLOR_FAMILY, IDC_COLOR_LIGHT,
          IDC_COLOR_DARK, IDC_LIGHT_LABEL, IDC_DARK_LABEL, IDC_SELECTION_HINT})
      ::ShowWindow(GetDlgItem(id), SW_HIDE);
  } else {
    ShowEditor(single_[draft_.acrylic() ? 0 : 1]);
    ::ShowWindow(GetDlgItem(IDC_EDIT_GROUP), SW_SHOW);
    ::ShowWindow(GetDlgItem(IDC_EDIT_SINGLE), SW_SHOW);
  }
  // The large owner-drawn card shares this area with the custom editor.
  // When the editor is revealed, explicitly raise it above the card; an
  // invalidated card may otherwise paint over its visible child controls.
  if (custom) {
    ::SetWindowPos(custom_palette_.window(), HWND_TOP, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
  } else {
    ::ShowWindow(custom_palette_.window(), SW_HIDE);
  }
  for (UINT id : {IDC_PALETTE_SCHEME_TAB, IDC_CUSTOM_PALETTE_TOGGLE})
    ::SetWindowPos(GetDlgItem(id), HWND_TOP, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
  ::InvalidateRect(GetDlgItem(IDC_APPEARANCE_CARD), nullptr, FALSE);
  if (custom)
    ::RedrawWindow(custom_palette_.window(), nullptr, nullptr,
                   RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
  if (ready_) {
    InvalidatePreviewCache();
    RefreshPreview();
  }
}

void UIStyleSettingsDialog::OnCustomPaletteChanged(size_t slot) {
  if (slot >= 4)
    return;
  const bool material = draft_.acrylic();
  draft_.SetAcrylic(slot < 2);
  draft_.SelectSingle(slot % 2 != 0, custom_palette_.Selection(slot));
  draft_.SetAcrylic(material);
  InvalidatePreviewCache();
  RefreshPreview();
}

void UIStyleSettingsDialog::OnCustomPaletteSourceSwitched() {
  const bool material = draft_.acrylic();
  for (size_t slot = 0; slot < custom_palette_base_colors_.size(); ++slot) {
    draft_.SetAcrylic(slot < 2);
    draft_.SelectSingle(slot % 2 != 0, custom_palette_base_colors_[slot]);
  }
  draft_.SetAcrylic(material);
  InvalidatePreviewCache();
  RefreshPreview();
}

void UIStyleSettingsDialog::OnCustomRoleSelected(size_t slot, int role) {
  custom_hint_slot_ = slot;
  custom_hint_role_ = role;
  custom_hint_started_ = ::GetTickCount64();
  ::KillTimer(m_hWnd, 1291);
  ::SetTimer(m_hWnd, 1291, 30, nullptr);
  InvalidatePreviewCache();
  RefreshPreview();
}

LRESULT UIStyleSettingsDialog::OnCustomPaletteToggle(WORD,
                                                     WORD id,
                                                     HWND,
                                                     BOOL&) {
  const bool custom = id == IDC_CUSTOM_PALETTE_TOGGLE;
  if (custom == custom_palette_visible_)
    return 0;
  if (custom && !custom_palette_.changed()) {
    custom_palette_base_colors_ = draft_.colors();
    custom_palette_.Load(draft_.colors());
  }
  ShowCustomPalette(custom);
  return 0;
}

void UIStyleSettingsDialog::ShowEditor(bool single) {
  single_[draft_.acrylic() ? 0 : 1] = single;
  const UINT group_state = single ? BST_UNCHECKED : BST_CHECKED;
  const UINT single_state = single ? BST_CHECKED : BST_UNCHECKED;
  if (IsDlgButtonChecked(IDC_EDIT_GROUP) != group_state)
    CheckDlgButton(IDC_EDIT_GROUP, group_state);
  if (IsDlgButtonChecked(IDC_EDIT_SINGLE) != single_state)
    CheckDlgButton(IDC_EDIT_SINGLE, single_state);
  ::SetDlgItemTextW(
      m_hWnd, IDC_LIGHT_LABEL,
      settings_navigation::LocalText(single ? L"浅色" : L"浅色/深色",
                                     single ? L"淺色" : L"淺色/深色",
                                     single ? L"Light" : L"Light / dark")
          .c_str());
  ::SetDlgItemTextW(
      m_hWnd, IDC_DARK_LABEL,
      settings_navigation::LocalText(L"深色", L"深色", L"Dark").c_str());
  HWND family = GetDlgItem(IDC_COLOR_FAMILY);
  HWND light = GetDlgItem(IDC_COLOR_LIGHT);
  HWND dark = GetDlgItem(IDC_COLOR_DARK);
  HWND light_label = GetDlgItem(IDC_LIGHT_LABEL);
  HWND dark_label = GetDlgItem(IDC_DARK_LABEL);
  bool visibility_changed = false;
  RECT dirty{};
  bool has_dirty = false;
  const auto show = [this, &visibility_changed, &dirty, &has_dirty](
                        HWND control, bool visible) {
    const bool has_visible_style =
        (::GetWindowLongPtrW(control, GWL_STYLE) & WS_VISIBLE) != 0;
    if (has_visible_style == visible)
      return;
    RECT control_bounds{};
    if (::GetWindowRect(control, &control_bounds)) {
      ::MapWindowPoints(HWND_DESKTOP, m_hWnd,
                        reinterpret_cast<POINT*>(&control_bounds), 2);
      RECT combined{};
      if (has_dirty)
        ::UnionRect(&combined, &dirty, &control_bounds);
      else
        combined = control_bounds;
      dirty = combined;
      has_dirty = true;
    }
    visibility_changed = true;
    ::SetWindowPos(control, nullptr, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                       SWP_NOREDRAW |
                       (visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
  };
  const bool scheme_visible = !custom_palette_visible_;
  show(family, scheme_visible && !single);
  show(light, scheme_visible && single);
  show(dark, scheme_visible && single);
  show(light_label, scheme_visible);
  show(dark_label, scheme_visible && single);
  RefreshThemeAvailability();
  if (visibility_changed) {
    // A hidden combo does not erase its old pixels. Repaint the owner-drawn
    // card first, then paint the controls that remain visible so switching
    // between paired and separate modes is presented as one complete frame.
    ::RedrawWindow(GetDlgItem(IDC_APPEARANCE_CARD), nullptr, nullptr,
                   RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
    if (has_dirty)
      ::RedrawWindow(
          m_hWnd, &dirty, nullptr,
          RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
  }
  const HWND controls[] = {light_label, dark_label, family, light, dark};
  for (HWND control : controls) {
    if (::IsWindowVisible(control))
      ::RedrawWindow(control, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_FRAME | RDW_UPDATENOW);
  }
}

void UIStyleSettingsDialog::RefreshThemeAvailability() {
  const bool single = IsDlgButtonChecked(IDC_EDIT_SINGLE) == BST_CHECKED;
  const auto mode = draft_.theme_mode();
  const bool light_enabled =
      !single || mode != weasel::AppearanceThemeMode::Dark;
  const bool dark_enabled =
      !single || mode != weasel::AppearanceThemeMode::Light;
  HWND light = GetDlgItem(IDC_COLOR_LIGHT);
  HWND dark = GetDlgItem(IDC_COLOR_DARK);
  if ((::IsWindowEnabled(light) != FALSE) != light_enabled)
    ::EnableWindow(light, light_enabled);
  if ((::IsWindowEnabled(dark) != FALSE) != dark_enabled)
    ::EnableWindow(dark, dark_enabled);
}
void UIStyleSettingsDialog::RefreshPreview() {
  bool mismatch = false;
  for (bool dark : {false, true}) {
    const auto current = draft_.current(dark);
    for (const auto& scheme : settings_->schemes()) {
      if (scheme.color_scheme_id == current &&
          !weasel::PaletteMatchesTheme(scheme.theme, dark))
        mismatch = true;
    }
  }
  CString message;
  if (mismatch)
    message = Text(IDS_PALETTE_MISMATCH);
  SetDlgItemText(IDC_SELECTION_HINT, message);
  ::ShowWindow(GetDlgItem(IDC_SELECTION_HINT),
               mismatch && !custom_palette_visible_ ? SW_SHOW : SW_HIDE);
  const bool pending = draft_.changed() || custom_palette_.changed();
  settings_navigation::SetUnappliedChanges(
      m_hWnd, settings_navigation::Page::Appearance, pending);
  ::EnableWindow(GetDlgItem(IDC_APPLY),
                 settings_navigation::HasAnyUnappliedChanges());
  if (ready_)
    PreparePreviews();
  ::InvalidateRect(GetDlgItem(IDC_PREVIEW_LIGHT), nullptr, FALSE);
  ::InvalidateRect(GetDlgItem(IDC_PREVIEW_DARK), nullptr, FALSE);
}

LRESULT UIStyleSettingsDialog::OnMaterial(WORD, WORD, HWND, BOOL&) {
  if (ready_) {
    const bool single = IsDlgButtonChecked(IDC_EDIT_SINGLE) == BST_CHECKED;
    draft_.SetAcrylic(IsDlgButtonChecked(IDC_ACRYLIC_ENABLED) == BST_CHECKED);
    single_[draft_.acrylic() ? 0 : 1] = single;
    InvalidatePreviewCache();
    RefreshMode(false);
  }
  return 0;
}

LRESULT UIStyleSettingsDialog::OnThemeMode(WORD notification,
                                           WORD,
                                           HWND,
                                           BOOL&) {
  if (!ready_ || notification != CBN_SELCHANGE)
    return 0;
  const int selected =
      CComboBox(GetDlgItem(IDC_APPEARANCE_THEME_MODE)).GetCurSel();
  if (selected < 0 || selected > 2)
    return 0;
  draft_.SetThemeMode(static_cast<weasel::AppearanceThemeMode>(selected));
  const bool single =
      selected != static_cast<int>(weasel::AppearanceThemeMode::FollowSystem);
  single_.fill(single);
  InvalidatePreviewCache();
  ShowEditor(single);
  RefreshPreview();
  return 0;
}

LRESULT UIStyleSettingsDialog::OnGroup(WORD, WORD, HWND, BOOL&) {
  if (!ready_)
    return 0;
  const int selected = CComboBox(GetDlgItem(IDC_COLOR_FAMILY)).GetCurSel();
  if (selected < 0 || static_cast<size_t>(selected) >= groups_.size())
    return 0;
  const int index = groups_[selected].index;
  if (index < 0) {
    ShowEditor(true);
    return 0;
  }
  custom_palette_.Discard(draft_.offset());
  custom_palette_.Discard(draft_.offset() + 1);
  const auto& group = settings_->groups()[index];
  draft_.SelectPair(group.light, group.dark);
  InvalidatePreviewCache();
  FillGroups();
  FillSingles();
  RefreshPreview();
  return 0;
}

LRESULT UIStyleSettingsDialog::OnSingle(WORD notification,
                                        WORD id,
                                        HWND,
                                        BOOL&) {
  if (!ready_ || notification != CBN_SELCHANGE)
    return 0;
  CComboBox combo(GetDlgItem(id));
  const int selected = combo.GetCurSel();
  const auto& entries = Entries(id);
  if (selected < 0 || static_cast<size_t>(selected) >= entries.size())
    return 0;
  const int index = entries[selected].index;
  if (index < 0)
    return 0;
  custom_palette_.Discard(draft_.offset() + (id == IDC_COLOR_DARK ? 1 : 0));
  draft_.SelectSingle(id == IDC_COLOR_DARK,
                      settings_->schemes()[index].color_scheme_id);
  InvalidatePreviewCache();
  FillGroups();
  FillSingles();
  RefreshPreview();
  return 0;
}

LRESULT UIStyleSettingsDialog::OnEditor(WORD, WORD id, HWND, BOOL&) {
  ShowEditor(id == IDC_EDIT_SINGLE);
  return 0;
}

LRESULT UIStyleSettingsDialog::OnAdjustAcrylic(WORD, WORD, HWND, BOOL&) {
  AcrylicMaterialDialog dialog(draft_.material());
  if (dialog.DoModal(::GetAncestor(m_hWnd, GA_ROOT)) == IDOK &&
      dialog.material() != draft_.material()) {
    draft_.SetMaterial(dialog.material());
    InvalidatePreviewCache();
    RefreshPreview();
  }
  return 0;
}

LRESULT UIStyleSettingsDialog::OnReset(WORD, WORD, HWND, BOOL&) {
  if (custom_palette_visible_) {
    custom_palette_.ResetAll();
    return 0;
  }
  custom_palette_.DiscardAll();
  draft_.Reset();
  single_.fill(false);
  InvalidatePreviewCache();
  RefreshMode();
  return 0;
}

LRESULT UIStyleSettingsDialog::OnCancel(WORD, WORD, HWND source, BOOL&) {
  if (CancelColorPicking()) {
    return 0;
  }
  if (!source && custom_palette_.picker_visible()) {
    custom_palette_.HidePicker();
    return 0;
  }
  if (settings_navigation::RequestClose(m_hWnd, IDCANCEL))
    return 0;
  if (ConfirmClose())
    EndDialog(IDCANCEL);
  return 0;
}

LRESULT UIStyleSettingsDialog::OnClose(UINT, WPARAM, LPARAM, BOOL&) {
  if (settings_navigation::RequestClose(m_hWnd, IDCANCEL))
    return 0;
  if (ConfirmClose())
    EndDialog(IDCANCEL);
  return 0;
}

bool UIStyleSettingsDialog::HasUnappliedChanges() const {
  return draft_.changed() || custom_palette_.changed();
}

bool UIStyleSettingsDialog::ConfirmClose() const {
  return ConfirmDiscard();
}

bool UIStyleSettingsDialog::ConfirmDiscard() const {
  if (!HasUnappliedChanges())
    return true;
  return ::MessageBoxW(
             m_hWnd,
             settings_navigation::LocalText(
                 L"候选框设置尚未应用。是否放弃这些更改？",
                 L"候選框設定尚未套用。是否放棄這些變更？",
                 L"Candidate window changes have not been applied. Discard "
                 L"them?")
                 .c_str(),
             settings_navigation::LocalText(L"未应用的设置", L"未套用的設定",
                                            L"Unapplied settings")
                 .c_str(),
             MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES;
}

LRESULT UIStyleSettingsDialog::OnNavigate(WORD, WORD id, HWND, BOOL&) {
  const auto page = settings_navigation::PageFromCommand(id);
  if (page == settings_navigation::Page::Appearance)
    return 0;
  if (settings_navigation::RequestNavigate(m_hWnd, id))
    return 0;
  if (!ConfirmDiscard())
    return 0;
  EndDialog(id);
  return 0;
}

LRESULT UIStyleSettingsDialog::OnDestroy(UINT, WPARAM, LPARAM, BOOL& handled) {
  ::KillTimer(m_hWnd, 1291);
  for (HBITMAP& bitmap : preview_bitmaps_) {
    if (bitmap)
      ::DeleteObject(bitmap);
    bitmap = nullptr;
  }
  if (graphics_token_)
    Gdiplus::GdiplusShutdown(graphics_token_);
  graphics_token_ = 0;
  handled = FALSE;
  return 0;
}

LRESULT UIStyleSettingsDialog::OnTimer(UINT, WPARAM id, LPARAM, BOOL& handled) {
  if (id != 1291) {
    handled = FALSE;
    return 0;
  }
  if (::GetTickCount64() - custom_hint_started_ >= 900) {
    ::KillTimer(m_hWnd, 1291);
    custom_hint_role_ = -1;
    custom_hint_started_ = 0;
  }
  InvalidatePreviewCache();
  RefreshPreview();
  return 0;
}

bool UIStyleSettingsDialog::ApplyChanges() {
  std::wstring name_error;
  if (custom_palette_.colors_changed() &&
      !custom_palette_.ValidName(&name_error)) {
    ::MessageBoxW(m_hWnd, name_error.c_str(), L"自定义配色",
                  MB_OK | MB_ICONWARNING);
    return false;
  }
  const auto custom_snapshot = custom_palette_.draft();
  const bool desired = draft_.acrylic();
  const auto desired_theme = draft_.theme_mode();
  const auto before = weasel::UserSettings::Load();
  const bool change_material = desired != draft_.saved_acrylic();
  const bool change_theme = desired_theme != draft_.saved_theme_mode();
  const bool change_acrylic_material =
      draft_.material() != draft_.saved_material();
  weasel::UserSettingsStore store;
  const bool settings_saved =
      (!change_acrylic_material ||
       draft_.material().Save(store) == ERROR_SUCCESS) &&
      (!change_material || store.WriteBool(weasel::kAcrylicEnabledSetting,
                                           desired) == ERROR_SUCCESS) &&
      (!change_theme ||
       store.WriteDword(weasel::kAppearanceThemeModeSetting,
                        static_cast<DWORD>(desired_theme)) == ERROR_SUCCESS);
  if (!settings_saved ||
      !settings_->SaveAppearance(
          draft_.colors(),
          custom_palette_.colors_changed() ? &custom_snapshot : nullptr,
          custom_palette_.deleted_schemes(), custom_palette_.deleted_groups(),
          custom_palette_.imported().schemes.empty()
              ? nullptr
              : &custom_palette_.imported())) {
    if (change_acrylic_material)
      before.acrylic_material.Save(store);
    if (change_material)
      store.WriteBool(weasel::kAcrylicEnabledSetting, before.acrylic);
    if (change_theme)
      store.WriteDword(weasel::kAppearanceThemeModeSetting,
                       static_cast<DWORD>(before.appearance_theme_mode));
    MSG_BY_IDS(IDS_STR_SCHEME_SAVE_FAILED, IDS_STR_WEASEL,
               MB_OK | MB_ICONERROR);
    return false;
  }
  saved_ = true;
  weasel::NotifyUserSettingsChanged();
  if (settings_->configuration_changed()) {
    if (Configurator().UpdateWorkspace(true) != 0)
      return false;
    deployed_ = true;
  }
  if (!settings_->LoadAppearance()) {
    MSG_BY_IDS(IDS_STR_SCHEME_SAVE_FAILED, IDS_STR_WEASEL,
               MB_OK | MB_ICONERROR);
    if (!settings_navigation::RequestClose(m_hWnd, IDOK))
      EndDialog(IDOK);
    return false;
  }
  const auto applied = settings_->ActiveAppearance();
  for (size_t i = 0; i < draft_.colors().size(); ++i) {
    if (!draft_.colors()[i].empty() && applied[i] != draft_.colors()[i]) {
      MSG_BY_IDS(IDS_STR_SCHEME_DEPLOY_FAILED, IDS_STR_WEASEL,
                 MB_OK | MB_ICONERROR);
      return false;
    }
    if (custom_snapshot.changed[i]) {
      for (size_t role = 0; role < candidate_palette::kRoles.size(); ++role) {
        if (settings_->PaletteRgba(applied[i], role, i % 2 != 0) !=
            custom_snapshot.colors[i][role]) {
          MSG_BY_IDS(IDS_STR_SCHEME_DEPLOY_FAILED, IDS_STR_WEASEL,
                     MB_OK | MB_ICONERROR);
          return false;
        }
      }
    }
  }
  const auto saved_settings = weasel::UserSettings::Load();
  draft_.Load(applied, saved_settings.acrylic,
              saved_settings.appearance_theme_mode,
              saved_settings.acrylic_material);
  custom_palette_.Saved(applied);
  custom_palette_base_colors_ = applied;
  InvalidatePreviewCache();
  RefreshMode();
  return true;
}

LRESULT UIStyleSettingsDialog::OnSave(WORD, WORD id, HWND, BOOL&) {
  if (settings_navigation::RequestApply(m_hWnd))
    return 0;
  if (ApplyChanges() && id == IDOK &&
      !settings_navigation::RequestClose(m_hWnd, IDOK))
    EndDialog(IDOK);
  return 0;
}

LRESULT UIStyleSettingsDialog::OnMeasureItem(UINT,
                                             WPARAM,
                                             LPARAM param,
                                             BOOL& handled) {
  const auto measure = reinterpret_cast<MEASUREITEMSTRUCT*>(param);
  if (measure->CtlID != IDC_APPEARANCE_THEME_MODE &&
      measure->CtlID != IDC_COLOR_FAMILY && measure->CtlID != IDC_COLOR_LIGHT &&
      measure->CtlID != IDC_COLOR_DARK) {
    handled = FALSE;
    return 0;
  }
  const auto& entries = Entries(measure->CtlID);
  const bool heading =
      measure->itemID < entries.size() && entries[measure->itemID].heading != 0;
  measure->itemHeight = item_height_ * (heading ? 2 : 1);
  return TRUE;
}

LRESULT UIStyleSettingsDialog::OnStaticColor(UINT,
                                             WPARAM dc,
                                             LPARAM window,
                                             BOOL& handled) {
  const int id = ::GetDlgCtrlID(reinterpret_cast<HWND>(window));
  const bool content = id == IDC_MATERIAL_HINT || id == IDC_EDITOR_HINT ||
                       id == IDC_PREVIEW_HINT || id == IDC_SELECTION_HINT ||
                       id == IDC_LIGHT_LABEL || id == IDC_DARK_LABEL ||
                       id == IDC_APPEARANCE_ACRYLIC_LABEL ||
                       id == IDC_APPEARANCE_ACRYLIC_STATE ||
                       id == IDC_APPEARANCE_THEME_LABEL ||
                       id == IDC_APPEARANCE_LIGHT_PREVIEW_LABEL ||
                       id == IDC_APPEARANCE_DARK_PREVIEW_LABEL;
  if (!content) {
    handled = FALSE;
    return 0;
  }
  const auto context = reinterpret_cast<HDC>(dc);
  if (id == IDC_MATERIAL_HINT || id == IDC_EDITOR_HINT ||
      id == IDC_PREVIEW_HINT || id == IDC_SELECTION_HINT)
    ::SetTextColor(context, settings_theme::GetColor(COLOR_GRAYTEXT));
  if ((id == IDC_LIGHT_LABEL &&
       !::IsWindowEnabled(GetDlgItem(IDC_COLOR_LIGHT))) ||
      (id == IDC_DARK_LABEL && !::IsWindowEnabled(GetDlgItem(IDC_COLOR_DARK))))
    ::SetTextColor(context, settings_theme::GetColor(COLOR_GRAYTEXT));
  ::SetBkMode(context, TRANSPARENT);
  return reinterpret_cast<LRESULT>(settings_theme::GetBrush(COLOR_WINDOW));
}

LRESULT UIStyleSettingsDialog::OnButtonColor(UINT,
                                             WPARAM dc,
                                             LPARAM window,
                                             BOOL& handled) {
  const int id = ::GetDlgCtrlID(reinterpret_cast<HWND>(window));
  if (id != IDC_ACRYLIC_ENABLED && id != IDC_EDIT_GROUP &&
      id != IDC_EDIT_SINGLE) {
    handled = FALSE;
    return 0;
  }
  const auto context = reinterpret_cast<HDC>(dc);
  ::SetBkColor(context, settings_theme::GetColor(COLOR_WINDOW));
  return reinterpret_cast<LRESULT>(settings_theme::GetBrush(COLOR_WINDOW));
}

void UIStyleSettingsDialog::DrawCombo(const DRAWITEMSTRUCT& draw) {
  const auto& entries = Entries(draw.CtlID);
  const int saved = ::SaveDC(draw.hDC);
  ::FillRect(draw.hDC, &draw.rcItem, settings_theme::GetBrush(COLOR_WINDOW));
  if (draw.itemID < entries.size()) {
    const auto& entry = entries[draw.itemID];
    RECT row = draw.rcItem;
    const bool field = (draw.itemState & ODS_COMBOBOXEDIT) != 0;
    ::SelectObject(draw.hDC, GetFont());
    ::SetBkMode(draw.hDC, TRANSPARENT);
    // Headings belong to the first selectable row in each group, so keyboard
    // navigation cannot accidentally select a heading as a palette.
    if (!field && entry.heading) {
      RECT heading = row;
      heading.bottom = heading.top + item_height_;
      heading.left += 7;
      ::SetTextColor(draw.hDC, settings_theme::GetColor(COLOR_GRAYTEXT));
      ::DrawTextW(draw.hDC, Text(entry.heading), -1, &heading,
                  DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
      row.top += item_height_;
    }
    const bool selected = (draw.itemState & ODS_SELECTED) != 0 && !field;
    const bool disabled = (draw.itemState & ODS_DISABLED) != 0;
    const COLORREF surface = settings_theme::GetColor(COLOR_WINDOW);
    const COLORREF selected_fill = settings_navigation::Mix(
        settings_theme::GetColor(COLOR_HIGHLIGHT), surface, 25);
    ::FillRect(draw.hDC, &row, settings_theme::GetBrush(COLOR_WINDOW));
    RECT selection = row;
    if (selected) {
      selection.left += 3;
      selection.top += 1;
      selection.right -= 3;
      selection.bottom -= 1;
      HBRUSH selection_brush = ::CreateSolidBrush(selected_fill);
      HPEN selection_pen = ::CreatePen(PS_NULL, 0, selected_fill);
      const HGDIOBJ old_brush = ::SelectObject(draw.hDC, selection_brush);
      const HGDIOBJ old_pen = ::SelectObject(draw.hDC, selection_pen);
      const int radius =
          (std::max)(6, ::MulDiv(8, ::GetDeviceCaps(draw.hDC, LOGPIXELSX), 96));
      ::RoundRect(draw.hDC, selection.left, selection.top, selection.right,
                  selection.bottom, radius, radius);
      ::SelectObject(draw.hDC, old_pen);
      ::SelectObject(draw.hDC, old_brush);
      ::DeleteObject(selection_pen);
      ::DeleteObject(selection_brush);
    }
    ::SetTextColor(draw.hDC, settings_theme::GetColor(
                                 disabled ? COLOR_GRAYTEXT : COLOR_WINDOWTEXT));
    if (selected) {
      const int marker_width =
          (std::max)(2, ::MulDiv(3, ::GetDeviceCaps(draw.hDC, LOGPIXELSX), 96));
      RECT marker{selection.left + 3,
                  selection.top + (selection.bottom - selection.top) / 4,
                  selection.left + 3 + marker_width,
                  row.bottom - (row.bottom - row.top) / 4};
      HBRUSH marker_brush =
          ::CreateSolidBrush(settings_theme::GetColor(COLOR_HIGHLIGHT));
      HRGN marker_region =
          ::CreateRoundRectRgn(marker.left, marker.top, marker.right,
                               marker.bottom, marker_width, marker_width);
      if (marker_region) {
        ::FillRgn(draw.hDC, marker_region, marker_brush);
        ::DeleteObject(marker_region);
      }
      ::DeleteObject(marker_brush);
    }
    RECT label = row;
    const int scale = ::GetDeviceCaps(draw.hDC, LOGPIXELSX);
    label.left += field      ? (std::max)(5, ::MulDiv(5, scale, 96))
                  : selected ? (std::max)(13, ::MulDiv(13, scale, 96))
                             : (std::max)(7, ::MulDiv(7, scale, 96));
    label.right -= (std::max)(5, ::MulDiv(5, scale, 96));
    ::DrawTextW(draw.hDC, entry.label, -1, &label,
                DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
  }
  ::RestoreDC(draw.hDC, saved);
}

void UIStyleSettingsDialog::InvalidatePreviewCache() {
  preview_dirty_.fill(true);
}

bool UIStyleSettingsDialog::PrepareForDisplay() {
  // Keep an edited draft and its original save-conflict snapshot intact.
  // An untouched preloaded page may have become stale while another page was
  // being edited, so refresh it before exposing any cached pixels.
  const auto user = weasel::UserSettings::Load();
  const bool sources_changed = settings_->AppearanceSourcesChanged();
  if (!draft_.changed() && !custom_palette_.changed() &&
      (sources_changed || user.acrylic != draft_.saved_acrylic() ||
       user.appearance_theme_mode != draft_.saved_theme_mode() ||
       user.acrylic_material != draft_.saved_material())) {
    if (sources_changed && !settings_->LoadAppearance())
      return false;
    draft_.Load(settings_->ActiveAppearance(), user.acrylic,
                user.appearance_theme_mode, user.acrylic_material);
    InvalidatePreviewCache();
    RefreshMode();
  }
  PreparePreviews();
  return preview_bitmaps_[0] && preview_bitmaps_[1] && !preview_dirty_[0] &&
         !preview_dirty_[1];
}

weasel::AppearancePreview UIStyleSettingsDialog::PreviewStyle(bool dark) {
  weasel::AppearancePreview preview{};
  preview.dpi = weasel::AppearancePreviewCache::Dpi(m_hWnd);
  preview.dark = dark;
  preview.acrylic = draft_.acrylic();
  preview.material = draft_.material();
  preview.horizontal = settings_->PreviewStyleBool("horizontal", false);
  auto scheme = draft_.current(preview.dark);
  if (scheme.empty()) {
    // "Follow configuration" still previews the effective original choice.
    const auto actual = settings_->ActiveAppearance();
    scheme = actual[draft_.offset() + (preview.dark ? 1 : 0)];
    if (scheme.empty() && preview.acrylic)
      scheme = actual[preview.dark ? 3 : 2];
  }
  const auto color = [&](const char* key, COLORREF light, COLORREF dark_color) {
    const size_t slot = draft_.offset() + (preview.dark ? 1 : 0);
    if (custom_palette_.draft().changed[slot] &&
        scheme == "custom:" + custom_palette_.draft().ids[slot]) {
      for (size_t role = 0; role < candidate_palette::kRoles.size(); ++role) {
        if (key == std::string(candidate_palette::kRoles[role].key)) {
          const uint32_t rgba = custom_palette_.draft().colors[slot][role];
          return RGB((rgba >> 24) & 255, (rgba >> 16) & 255, (rgba >> 8) & 255);
        }
      }
    }
    return settings_->PreviewColor(scheme, key,
                                   preview.dark ? dark_color : light);
  };
  preview.background = color("back_color", RGB(249, 249, 249), RGB(44, 44, 44));
  preview.border = color("border_color", RGB(213, 213, 213), RGB(80, 80, 80));
  preview.text =
      color("candidate_text_color", RGB(32, 32, 32), RGB(242, 242, 242));
  preview.label = color("label_color", RGB(104, 104, 104), RGB(176, 176, 176));
  preview.highlight = color("hilited_candidate_back_color", RGB(229, 229, 229),
                            RGB(66, 66, 66));
  preview.highlighted_text = color("hilited_candidate_text_color",
                                   RGB(17, 17, 17), RGB(255, 255, 255));
  preview.highlighted_label =
      color("hilited_label_color", RGB(0, 103, 192), RGB(96, 205, 255));
  preview.mark =
      color("hilited_mark_color", RGB(0, 103, 192), RGB(96, 205, 255));
  preview.radius =
      static_cast<float>(settings_->PreviewLayoutInt("corner_radius", 11));
  preview.highlight_radius =
      static_cast<float>(settings_->PreviewLayoutInt("round_corner", 8));
  preview.border_width =
      static_cast<float>(settings_->PreviewLayoutInt("border_width", 1));
  preview.min_width = settings_->PreviewLayoutInt("min_width", 130);
  preview.max_width = settings_->PreviewLayoutInt("max_width", 0);
  preview.margin_x = settings_->PreviewLayoutInt("margin_x", 11);
  preview.margin_y = settings_->PreviewLayoutInt("margin_y", 7);
  preview.spacing = settings_->PreviewLayoutInt("spacing", 5);
  preview.candidate_spacing =
      settings_->PreviewLayoutInt("candidate_spacing", 6);
  preview.hilite_spacing = settings_->PreviewLayoutInt("hilite_spacing", 5);
  preview.hilite_padding_x = settings_->PreviewLayoutInt("hilite_padding_x", 8);
  preview.hilite_padding_y = settings_->PreviewLayoutInt("hilite_padding_y", 4);
  preview.font_point = settings_->PreviewStyleInt("font_point", 11);
  preview.label_font_point = settings_->PreviewStyleInt("label_font_point", 9);
  preview.font_face =
      settings_->PreviewStyleString("font_face", L"Microsoft YaHei");
  preview.label_font_face = settings_->PreviewStyleString(
      "label_font_face", preview.font_face.c_str());
  preview.page_background = settings_theme::GetColor(COLOR_BTNFACE);
  preview.title = settings_navigation::LocalText(
      dark ? L"预览 • 深色" : L"预览 • 浅色",
      dark ? L"預覽 • 深色" : L"預覽 • 淺色",
      dark ? L"Preview • Dark" : L"Preview • Light");
  if (custom_palette_visible_) {
    preview.editing_preview = dark == custom_palette_.editing_dark();
    preview.title = settings_navigation::LocalText(
        dark ? (preview.editing_preview ? L"深色 · 当前编辑"
                                        : L"深色 · 对照预览")
             : (preview.editing_preview ? L"浅色 · 当前编辑"
                                        : L"浅色 · 对照预览"),
        dark ? (preview.editing_preview ? L"深色 · 當前編輯"
                                        : L"深色 · 對照預覽")
             : (preview.editing_preview ? L"淺色 · 當前編輯"
                                        : L"淺色 · 對照預覽"),
        dark ? (preview.editing_preview ? L"Dark · Editing" : L"Dark · Compare")
             : (preview.editing_preview ? L"Light · Editing"
                                        : L"Light · Compare"));
  }
  preview.candidates = {
      static_cast<LPCWSTR>(Text(IDS_APPEARANCE_SAMPLE)),
      static_cast<LPCWSTR>(Text(IDS_APPEARANCE_SAMPLE_2)),
      static_cast<LPCWSTR>(Text(IDS_APPEARANCE_SAMPLE_3)),
      settings_navigation::LocalText(L"泥好", L"泥好", L"Input"),
      settings_navigation::LocalText(L"你号", L"你號", L"Method")};
  const size_t slot = draft_.offset() + (dark ? 1 : 0);
  if (custom_palette_visible_) {
    preview.custom_palette = true;
    preview.custom_rgba = custom_palette_.draft().colors[slot];
  }
  if (custom_palette_visible_ && custom_hint_role_ >= 0 &&
      slot == custom_hint_slot_) {
    preview.candidate_color_hint = custom_hint_role_;
    const ULONGLONG elapsed = ::GetTickCount64() - custom_hint_started_;
    if (elapsed < 120)
      preview.candidate_hint_alpha = static_cast<BYTE>(52 * elapsed / 120);
    else if (elapsed < 520)
      preview.candidate_hint_alpha = 52;
    else if (elapsed < 900)
      preview.candidate_hint_alpha =
          static_cast<BYTE>(52 * (900 - elapsed) / 380);
  }
  return preview;
}

void UIStyleSettingsDialog::PreparePreview(size_t index) {
  const auto started = settings_performance::Now();
  if (!graphics_token_ || index >= preview_bitmaps_.size())
    return;
  HWND control = GetDlgItem(index ? IDC_PREVIEW_DARK : IDC_PREVIEW_LIGHT);
  RECT bounds{};
  if (!control || !::GetClientRect(control, &bounds))
    return;
  const int width = bounds.right - bounds.left;
  const int height = bounds.bottom - bounds.top;
  if (width <= 0 || height <= 0)
    return;
  const auto style = PreviewStyle(index != 0);
  const auto cache_key = weasel::AppearancePreviewCache::Key(
      style, GetFont(), style.dpi, width, height);
  const auto key = style.candidate_color_hint < 0
                       ? cache_key
                       : cache_key + ":color-hint:" +
                             std::to_string(style.candidate_color_hint);
  // The released preview cache key does not include the new editor's 22
  // RGBA values.  Never load or save cached pixels while custom colors are
  // being edited, or a color change can redisplay an older preview image.
  const bool cacheable =
      !style.custom_palette && style.candidate_color_hint < 0;
  if (!preview_dirty_[index] && preview_bitmaps_[index] &&
      preview_keys_[index] == key && preview_sizes_[index].cx == width &&
      preview_sizes_[index].cy == height)
    return;

  if (HBITMAP cached = cacheable ? weasel::AppearancePreviewCache::Load(
                                       index, key, width, height)
                                 : nullptr) {
    if (preview_bitmaps_[index])
      ::DeleteObject(preview_bitmaps_[index]);
    preview_bitmaps_[index] = cached;
    preview_sizes_[index] = {width, height};
    preview_keys_[index] = key;
    preview_dirty_[index] = false;
    settings_performance::Record(index ? "cache.dark" : "cache.light", started);
    return;
  }

  HDC target = ::GetDC(control);
  HDC buffer = target ? ::CreateCompatibleDC(target) : nullptr;
  HBITMAP bitmap =
      buffer ? ::CreateCompatibleBitmap(target, width, height) : nullptr;
  if (buffer && bitmap) {
    const HGDIOBJ previous = ::SelectObject(buffer, bitmap);
    const RECT preview_bounds{0, 0, width, height};
    const bool rendered =
        weasel::DrawAppearancePreview(buffer, preview_bounds, GetFont(), style);
    settings_performance::Record(index ? "preview.dark" : "preview.light",
                                 started);
    ::SelectObject(buffer, previous);
    if (rendered) {
      if (cacheable)
        weasel::AppearancePreviewCache::Save(index, key, bitmap, target, width,
                                             height);
      if (preview_bitmaps_[index])
        ::DeleteObject(preview_bitmaps_[index]);
      preview_bitmaps_[index] = bitmap;
      preview_sizes_[index] = {width, height};
      preview_keys_[index] = key;
      preview_dirty_[index] = false;
      bitmap = nullptr;
    }
  }
  if (bitmap)
    ::DeleteObject(bitmap);
  if (buffer)
    ::DeleteDC(buffer);
  if (target)
    ::ReleaseDC(control, target);
}

void UIStyleSettingsDialog::PreparePreviews() {
  PreparePreview(0);
  PreparePreview(1);
}

LRESULT UIStyleSettingsDialog::OnDrawItem(UINT,
                                          WPARAM,
                                          LPARAM param,
                                          BOOL& handled) {
  const auto draw = reinterpret_cast<DRAWITEMSTRUCT*>(param);
  if (draw->CtlID == IDC_APPEARANCE_CARD ||
      draw->CtlID == IDC_APPEARANCE_ACRYLIC_CARD ||
      draw->CtlID == IDC_APPEARANCE_THEME_CARD) {
    settings_navigation::DrawCard(*draw);
    return TRUE;
  }
  if (draw->CtlID == IDC_APPEARANCE_THEME_MODE ||
      draw->CtlID == IDC_COLOR_FAMILY || draw->CtlID == IDC_COLOR_LIGHT ||
      draw->CtlID == IDC_COLOR_DARK) {
    DrawCombo(*draw);
    return TRUE;
  }
  if (draw->CtlID != IDC_PREVIEW_LIGHT && draw->CtlID != IDC_PREVIEW_DARK) {
    handled = FALSE;
    return 0;
  }
  const size_t index = draw->CtlID == IDC_PREVIEW_DARK ? 1 : 0;
  PreparePreview(index);
  if (!preview_bitmaps_[index])
    return TRUE;
  HDC buffer = ::CreateCompatibleDC(draw->hDC);
  if (buffer) {
    const HGDIOBJ previous = ::SelectObject(buffer, preview_bitmaps_[index]);
    ::BitBlt(draw->hDC, draw->rcItem.left, draw->rcItem.top,
             draw->rcItem.right - draw->rcItem.left,
             draw->rcItem.bottom - draw->rcItem.top, buffer, 0, 0, SRCCOPY);
    ::SelectObject(buffer, previous);
    ::DeleteDC(buffer);
  }
  return TRUE;
}
