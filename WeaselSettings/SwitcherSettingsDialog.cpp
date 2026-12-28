#include "stdafx.h"
#include "SwitcherSettingsDialog.h"

#include "Configurator.h"
#include "WanxiangUpdateManager.h"
#include "WanxiangSchemeManager.h"
#include "WeaselDeployer.h"
#include <WeaselSwitches.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <map>
#include <regex>
#include <set>
#include <thread>

#include <rime_levers_api.h>
#include <WeaselUtility.h>

namespace {
constexpr UINT_PTR kModelTimer = 1;
constexpr int kUpdateSmart =
    static_cast<int>(WanxiangUpdateManager::Frequency::Smart);
constexpr int kUpdateDaily =
    static_cast<int>(WanxiangUpdateManager::Frequency::Daily);
constexpr int kUpdateWeekly =
    static_cast<int>(WanxiangUpdateManager::Frequency::Weekly);
constexpr int kUpdateMonthly =
    static_cast<int>(WanxiangUpdateManager::Frequency::Monthly);
constexpr int kUpdateDisabled =
    static_cast<int>(WanxiangUpdateManager::Frequency::Disabled);

std::wstring CollectDeploymentErrors(
    const std::filesystem::file_time_type& started) {
  std::set<std::wstring> unique;
  std::wstring details;
  std::error_code error;
  const auto log_directory = WeaselLogPath();
  if (!std::filesystem::is_directory(log_directory, error))
    return {};
  for (const auto& entry :
       std::filesystem::directory_iterator(log_directory, error)) {
    if (error || !entry.is_regular_file())
      continue;
    const auto name = entry.path().filename().wstring();
    if (name.find(L".log.WARNING.") == std::wstring::npos &&
        name.find(L".log.ERROR.") == std::wstring::npos)
      continue;
    if (entry.last_write_time(error) + std::chrono::seconds(2) < started) {
      error.clear();
      continue;
    }
    std::ifstream input(entry.path(), std::ios::binary);
    std::string line;
    while (std::getline(input, line)) {
      if (line.empty() || line.front() != 'E')
        continue;
      const auto marker = line.find("] ");
      const std::wstring message =
          u8tow(marker == std::string::npos ? line : line.substr(marker + 2));
      if (!unique.insert(message).second)
        continue;
      if (!details.empty())
        details += L"\n";
      details += L"• " + message;
      if (unique.size() >= 8)
        return details;
    }
  }
  return details;
}

struct InputMode {
  const wchar_t* value;
  const wchar_t* simplified;
  const wchar_t* traditional;
  const wchar_t* english;
};

constexpr InputMode kInputModes[] = {
    {L"全拼", L"全拼", L"全拼", L"Full Pinyin"},
    {L"小鹤双拼", L"小鹤双拼", L"小鶴雙拼", L"Flypy"},
    {L"自然码", L"自然码", L"自然碼", L"Ziranma"},
    {L"微软双拼", L"微软双拼", L"微軟雙拼", L"Microsoft Shuangpin"},
    {L"搜狗双拼", L"搜狗双拼", L"搜狗雙拼", L"Sogou Shuangpin"},
    {L"智能ABC", L"智能 ABC", L"智能 ABC", L"Intelligent ABC"},
    {L"紫光双拼", L"紫光双拼", L"紫光雙拼", L"Ziguang Shuangpin"},
    {L"拼音加加", L"拼音加加", L"拼音加加", L"Pinyin Jiajia"},
    {L"国标双拼", L"国标双拼", L"國標雙拼", L"GB Shuangpin"},
    {L"乱序17", L"乱序 17", L"亂序 17", L"Luanxu 17"},
    {L"蓝天双拼", L"蓝天双拼", L"藍天雙拼", L"Lantian Shuangpin"},
    {L"自然龙", L"自然龙", L"自然龍", L"Ziranlong"},
    {L"汉心龙", L"汉心龙", L"漢心龍", L"Hanxinlong"},
    {L"首道双拼", L"首道双拼", L"首道雙拼", L"Shoudao Shuangpin"},
    {L"大牛双拼", L"大牛双拼", L"大牛雙拼", L"Daniu Shuangpin"},
};

struct ModeFile {
  const wchar_t* name;
  const char* expression;
};

constexpr ModeFile kModeFiles[] = {
    {L"wanxiang_lite.custom.yaml",
     "((?:^|\\n)[ \\t]*-[ \\t]*wanxiang_algebra:/lite/)[^\\s#]+"},
    {L"wanxiang_mixedcode.custom.yaml",
     "((?:^|\\n)[ \\t]*(?:-[ \\t]*|__patch:[ \\t]*)"
     "wanxiang_algebra:/mixed/)"
     "[^\\s#]+"},
    {L"wanxiang_reverse.custom.yaml",
     "((?:^|\\n)[ \\t]*(?:-[ \\t]*|__include:[ \\t]*)"
     "wanxiang_algebra:/reverse/)"
     "[^\\s#]+"},
    {L"wanxiang_english.custom.yaml",
     "((?:^|\\n)[ \\t]*(?:-[ \\t]*|__patch:[ \\t]*)"
     "wanxiang_algebra:/english/)"
     "[^\\s#]+"},
};

bool ReadFile(const std::filesystem::path& path, std::string* text) {
  std::ifstream input(path, std::ios::binary);
  if (!input)
    return false;
  text->assign(std::istreambuf_iterator<char>(input),
               std::istreambuf_iterator<char>());
  return !input.bad();
}

bool WriteFile(const std::filesystem::path& path, const std::string& text) {
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  output.write(text.data(), text.size());
  output.flush();
  return output.good();
}

std::wstring EscapeLinkText(const std::wstring& text) {
  std::wstring escaped;
  for (const auto character : text) {
    if (character == L'&')
      escaped += L"&amp;";
    else if (character == L'<')
      escaped += L"&lt;";
    else if (character == L'>')
      escaped += L"&gt;";
    else
      escaped += character;
  }
  return escaped;
}

std::wstring Localize(const wchar_t* simplified,
                      const wchar_t* traditional,
                      const wchar_t* english) {
  const LANGID language = GetThreadUILanguage();
  if (PRIMARYLANGID(language) != LANG_CHINESE)
    return english;
  const WORD sublanguage = SUBLANGID(language);
  return sublanguage == SUBLANG_CHINESE_SIMPLIFIED ||
                 sublanguage == SUBLANG_CHINESE_SINGAPORE
             ? simplified
             : traditional;
}

void LayoutInputPage(HWND dialog) {
  using settings_navigation::MoveControl;
  MoveControl(dialog, IDC_SCHEMA_LAST_CHECK, 280, 262, 176, 10);
  MoveControl(dialog, IDC_CHECK_SCHEME_UPDATES, 462, 258, 64,
              settings_navigation::kButtonHeightDlu);
  MoveControl(dialog, IDC_SCHEMA_LIST_LABEL, settings_navigation::kPageInsetDlu,
              10, 170, 10);
  MoveControl(dialog, IDC_SCHEMA_DETAIL_LABEL, 196, 10, 330, 10);
  MoveControl(dialog, IDC_SCHEMA_LIST_PANEL, settings_navigation::kPageInsetDlu,
              24, 170, settings_navigation::kPageCardsBottomDlu - 24);
  MoveControl(dialog, IDC_SCHEMA_DETAIL_GROUP, 196, 24, 330,
              settings_navigation::kPageCardsBottomDlu - 24);
  MoveControl(dialog, IDC_SCHEMA_LIST, 16, 26, 166, 200);
  MoveControl(dialog, IDC_SCHEMA_DETAIL_NAME, 210, 36, 142, 12);
  MoveControl(dialog, IDC_SCHEMA_DETAIL_VERSION, 354, 36, 58, 12);
  MoveControl(dialog, IDC_INPUT_MODE, 432, 32,
              settings_navigation::kComboWidthDlu,
              settings_navigation::kButtonHeightDlu);
  MoveControl(dialog, IDC_SCHEMA_DESCRIPTION, 210, 52, 302, 66);
  MoveControl(dialog, IDC_MODEL_GROUP, 210, 126, 302, 1);
  MoveControl(dialog, IDC_MODEL_NAME, 210, 137, 150, 12);
  MoveControl(dialog, IDC_MODEL_SECONDARY, 348, 134,
              settings_navigation::kSecondaryButtonWidthDlu,
              settings_navigation::kButtonHeightDlu);
  MoveControl(dialog, IDC_MODEL_DOWNLOAD, 432, 134,
              settings_navigation::kActionButtonWidthDlu,
              settings_navigation::kButtonHeightDlu);
  MoveControl(dialog, IDC_MODEL_DESCRIPTION, 210, 157, 302, 10);
  MoveControl(dialog, IDC_MODEL_SOURCE, 355, 157, 157, 10);
  MoveControl(dialog, IDC_MODEL_NOTE, 210, 170, 302, 10);
  MoveControl(dialog, IDC_MODEL_DOWNLOAD_STATUS, 210, 185, 302, 10);
  MoveControl(dialog, IDC_MODEL_PROGRESS, 210, 202, 124, 6);
  MoveControl(dialog, IDC_MODEL_PROGRESS_TEXT, 336, 199, 28, 12);
  MoveControl(dialog, IDC_SCHEMA_UPDATE_SETTINGS, 432, 230,
              settings_navigation::kComboWidthDlu,
              settings_navigation::kButtonHeightDlu);
}

std::map<int, int> ReadSwitchDefaults(const std::filesystem::path& path) {
  std::map<int, int> values;
  std::string text;
  if (!ReadFile(path, &text))
    return values;
  const std::regex key(
      R"(^[ \t]{2}['\"]?switches/@([0-9]+)/reset['\"]?[ \t]*:[ \t]*(-?[0-9]+)(?:[ \t]*#.*)?$)");
  bool in_patch = false;
  size_t at = 0;
  while (at < text.size()) {
    const auto end = text.find('\n', at);
    std::string line = text.substr(
        at, end == std::string::npos ? std::string::npos : end - at);
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    if (at == 0 && line.rfind("\xEF\xBB\xBF", 0) == 0)
      line.erase(0, 3);
    if (line.rfind("patch:", 0) == 0) {
      in_patch = true;
    } else if (in_patch && !line.empty() && line.front() != ' ' &&
               line.front() != '\t' && line.front() != '#') {
      in_patch = false;
    }
    std::smatch match;
    if (in_patch && std::regex_match(line, match, key)) {
      try {
        values[std::stoi(match[1])] = std::stoi(match[2]);
      } catch (const std::exception&) {
        // An out-of-range key cannot be edited by the switch dialog.
      }
    }
    if (end == std::string::npos)
      break;
    at = end + 1;
  }
  return values;
}

bool ReadBaseSwitchResets(const std::string& schema_id,
                          std::map<int, int>* resets) {
  const auto filename = u8tow(schema_id + ".schema.yaml");
  std::string yaml;
  if (!ReadFile(WeaselUserDataPath() / filename, &yaml) &&
      !ReadFile(WeaselSharedDataPath() / filename, &yaml))
    return false;
  RimeApi* api = rime_get_api();
  if (!api || !api->config_load_string)
    return false;
  RimeConfig config{};
  const bool loaded = api->config_load_string(&config, yaml.c_str());
  if (loaded) {
    const auto count = api->config_list_size(&config, "switches");
    for (size_t i = 0; i < count && i < 128; ++i) {
      int reset = -1;
      const auto key = "switches/@" + std::to_string(i) + "/reset";
      if (api->config_get_int(&config, key.c_str(), &reset))
        (*resets)[static_cast<int>(i)] = reset;
    }
  }
  if (config.ptr)
    api->config_close(&config);
  return loaded;
}

bool RewriteSwitchDefaults(const std::string& original,
                           const std::map<int, int>& before,
                           const std::map<int, int>& after,
                           std::string* result) {
  const std::string eol =
      original.find("\r\n") != std::string::npos ? "\r\n" : "\n";
  const std::regex key(
      R"(^[ \t]{2}['\"]?switches/@([0-9]+)/reset['\"]?[ \t]*:[ \t]*(-?[0-9]+)([ \t]*(?:#.*)?)$)");
  std::vector<std::string> lines;
  for (size_t at = 0; at < original.size();) {
    const auto end = original.find('\n', at);
    lines.push_back(original.substr(
        at, end == std::string::npos ? std::string::npos : end - at + 1));
    if (end == std::string::npos)
      break;
    at = end + 1;
  }
  size_t patch_begin = lines.size();
  size_t patch_end = lines.size();
  for (size_t i = 0; i < lines.size(); ++i) {
    std::string plain = lines[i];
    while (!plain.empty() && (plain.back() == '\n' || plain.back() == '\r'))
      plain.pop_back();
    if (i == 0 && plain.rfind("\xEF\xBB\xBF", 0) == 0)
      plain.erase(0, 3);
    if (plain.rfind("patch:", 0) == 0) {
      if (patch_begin != lines.size() ||
          !std::regex_match(plain, std::regex(R"(^patch:[ \t]*(?:#.*)?$)")))
        return false;
      patch_begin = i;
    } else if (patch_begin != lines.size() && patch_end == lines.size() &&
               i > patch_begin && !plain.empty() && plain.front() != ' ' &&
               plain.front() != '\t' && plain.front() != '#') {
      patch_end = i;
    }
  }
  if (patch_begin == lines.size()) {
    if (!lines.empty() && lines.back().back() != '\n')
      lines.back() += eol;
    patch_begin = lines.size();
    lines.push_back("patch:" + eol);
    patch_end = lines.size();
  } else if (patch_end == lines.size()) {
    patch_end = lines.size();
  }
  std::set<int> seen;
  for (size_t i = patch_begin + 1; i < patch_end; ++i) {
    std::string plain = lines[i];
    while (!plain.empty() && (plain.back() == '\n' || plain.back() == '\r'))
      plain.pop_back();
    std::smatch match;
    if (!std::regex_match(plain, match, key))
      continue;
    int index = -1;
    try {
      index = std::stoi(match[1]);
    } catch (const std::exception&) {
      return false;
    }
    if (!before.count(index) && !after.count(index))
      continue;
    if (!seen.insert(index).second)
      return false;
    const auto current = after.find(index);
    if (current == after.end()) {
      lines[i].clear();
    } else if (!before.count(index) || before.at(index) != current->second) {
      const std::string suffix =
          lines[i].size() >= 2 && lines[i].substr(lines[i].size() - 2) == "\r\n"
              ? "\r\n"
              : (lines[i].back() == '\n' ? "\n" : "");
      lines[i] = "  switches/@" + std::to_string(index) +
                 "/reset: " + std::to_string(current->second) + match[3].str() +
                 suffix;
    }
  }
  std::string additions;
  for (const auto& [index, value] : after) {
    if (!seen.count(index))
      additions += "  switches/@" + std::to_string(index) +
                   "/reset: " + std::to_string(value) + eol;
  }
  if (patch_end > patch_begin + 1 && !lines[patch_end - 1].empty() &&
      lines[patch_end - 1].back() != '\n')
    lines[patch_end - 1] += eol;
  lines.insert(lines.begin() + patch_end, additions);
  result->clear();
  for (const auto& line : lines)
    *result += line;
  RimeConfig verify{};
  const bool valid =
      rime_get_api()->config_load_string(&verify, result->c_str());
  if (verify.ptr)
    rime_get_api()->config_close(&verify);
  return valid;
}

bool WriteSwitchFile(const std::filesystem::path& path,
                     const std::string& bytes) {
  const auto temporary = path.wstring() + L".switch-default.tmp";
  if (!WriteFile(temporary, bytes)) {
    ::DeleteFileW(temporary.c_str());
    return false;
  }
  if (!::MoveFileExW(temporary.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    ::DeleteFileW(temporary.c_str());
    return false;
  }
  return true;
}

class SwitchDefaultsDialog : public CDialogImpl<SwitchDefaultsDialog> {
 public:
  enum { IDD = IDD_SWITCH_DEFAULTS };
  SwitchDefaultsDialog(const std::vector<weasel::SwitchGroup>& groups,
                       std::map<int, int>* values)
      : groups_(groups), values_(values) {}

  BEGIN_MSG_MAP(SwitchDefaultsDialog)
  MESSAGE_HANDLER(WM_INITDIALOG, OnInit)
  MESSAGE_HANDLER(WM_ERASEBKGND, OnColor)
  MESSAGE_HANDLER(WM_CTLCOLORDLG, OnColor)
  MESSAGE_HANDLER(WM_CTLCOLORSTATIC, OnColor)
  MESSAGE_HANDLER(WM_MOUSEWHEEL, OnMouseWheel)
  MESSAGE_HANDLER(WM_DRAWITEM, OnDrawItem)
  MESSAGE_HANDLER(WM_MEASUREITEM, OnMeasureItem)
  COMMAND_ID_HANDLER(IDOK, OnOK)
  COMMAND_ID_HANDLER(IDCANCEL, OnCancel)
  END_MSG_MAP()

 private:
  struct Row {
    HWND label = nullptr;
    HWND combo = nullptr;
    HWND toggle = nullptr;
    HWND reset = nullptr;
    HWND value_label = nullptr;
    int top = 0;
    int selected = -1;
    int initial = -1;
  };

  static LRESULT CALLBACK ComboProc(HWND window,
                                    UINT message,
                                    WPARAM wparam,
                                    LPARAM lparam,
                                    UINT_PTR,
                                    DWORD_PTR data) {
    auto* self = reinterpret_cast<SwitchDefaultsDialog*>(data);
    if (message == WM_MOUSEWHEEL &&
        !::SendMessageW(window, CB_GETDROPPEDSTATE, 0, 0))
      return ::SendMessageW(self->view_, message, wparam, lparam);
    if (message == WM_NCDESTROY)
      ::RemoveWindowSubclass(window, ComboProc, 18);
    return ::DefSubclassProc(window, message, wparam, lparam);
  }

  static LRESULT CALLBACK RowControlProc(HWND window,
                                         UINT message,
                                         WPARAM wparam,
                                         LPARAM lparam,
                                         UINT_PTR,
                                         DWORD_PTR data) {
    auto* self = reinterpret_cast<SwitchDefaultsDialog*>(data);
    if (message == WM_MOUSEWHEEL)
      return ::SendMessageW(self->view_, message, wparam, lparam);
    if (message == WM_NCDESTROY)
      ::RemoveWindowSubclass(window, RowControlProc, 20);
    return ::DefSubclassProc(window, message, wparam, lparam);
  }

  static LRESULT CALLBACK ViewProc(HWND window,
                                   UINT message,
                                   WPARAM wparam,
                                   LPARAM lparam,
                                   UINT_PTR,
                                   DWORD_PTR data) {
    auto* self = reinterpret_cast<SwitchDefaultsDialog*>(data);
    if (message == WM_ERASEBKGND) {
      RECT bounds{};
      ::GetClientRect(window, &bounds);
      ::FillRect(reinterpret_cast<HDC>(wparam), &bounds,
                 settings_theme::GetBrush(COLOR_WINDOW));
      return 1;
    }
    if (message == WM_CTLCOLORSTATIC) {
      HDC dc = reinterpret_cast<HDC>(wparam);
      const int id = ::GetDlgCtrlID(reinterpret_cast<HWND>(lparam));
      ::SetTextColor(dc, settings_theme::GetColor(id >= 2300 && id < 2428
                                                      ? COLOR_GRAYTEXT
                                                      : COLOR_WINDOWTEXT));
      ::SetBkColor(dc, settings_theme::GetColor(COLOR_WINDOW));
      return reinterpret_cast<LRESULT>(settings_theme::GetBrush(COLOR_WINDOW));
    }
    if (message == WM_MEASUREITEM) {
      auto* measure = reinterpret_cast<MEASUREITEMSTRUCT*>(lparam);
      if (measure && measure->CtlType == ODT_COMBOBOX) {
        measure->itemHeight =
            settings_navigation::MeasureComboItemHeight(self->m_hWnd);
        return TRUE;
      }
    }
    if (message == WM_DRAWITEM) {
      const auto* draw = reinterpret_cast<const DRAWITEMSTRUCT*>(lparam);
      if (draw && draw->CtlType == ODT_COMBOBOX) {
        settings_navigation::DrawComboItem(*draw);
        return TRUE;
      }
    }
    if (message == WM_VSCROLL || message == WM_MOUSEWHEEL) {
      const int page = self->view_height_;
      const int maximum = (std::max)(0, self->content_height_ - page);
      int next = self->scroll_;
      if (message == WM_MOUSEWHEEL) {
        const int pixels_per_notch = (std::max)(12, self->row_height_ / 2);
        const long long scaled =
            self->wheel_remainder_ +
            static_cast<long long>(GET_WHEEL_DELTA_WPARAM(wparam)) *
                pixels_per_notch;
        const int pixels = static_cast<int>(scaled / WHEEL_DELTA);
        self->wheel_remainder_ = static_cast<int>(
            scaled - static_cast<long long>(pixels) * WHEEL_DELTA);
        next -= pixels;
      } else {
        switch (LOWORD(wparam)) {
          case SB_LINEUP:
            next -= self->row_height_ / 2;
            break;
          case SB_LINEDOWN:
            next += self->row_height_ / 2;
            break;
          case SB_PAGEUP:
            next -= page;
            break;
          case SB_PAGEDOWN:
            next += page;
            break;
          case SB_THUMBTRACK:
          case SB_THUMBPOSITION: {
            SCROLLINFO info{sizeof(info), SIF_TRACKPOS};
            ::GetScrollInfo(self->scrollbar_, SB_CTL, &info);
            next = info.nTrackPos;
            break;
          }
          default:
            return 0;
        }
      }
      next = (std::clamp)(next, 0, maximum);
      if (next != self->scroll_) {
        self->scroll_ = next;
        ::SetScrollPos(self->scrollbar_, SB_CTL, next, TRUE);
        self->ScrollRows();
      }
      return 0;
    }
    if (message == WM_NCDESTROY)
      ::RemoveWindowSubclass(window, ViewProc, 17);
    return ::DefSubclassProc(window, message, wparam, lparam);
  }

  static LRESULT CALLBACK ContentProc(HWND window,
                                      UINT message,
                                      WPARAM wparam,
                                      LPARAM lparam,
                                      UINT_PTR,
                                      DWORD_PTR data) {
    auto* self = reinterpret_cast<SwitchDefaultsDialog*>(data);
    if (message == WM_ERASEBKGND) {
      RECT bounds{};
      ::GetClientRect(window, &bounds);
      ::FillRect(reinterpret_cast<HDC>(wparam), &bounds,
                 settings_theme::GetBrush(COLOR_WINDOW));
      return 1;
    }
    if (message == WM_CTLCOLORSTATIC || message == WM_DRAWITEM ||
        message == WM_MEASUREITEM || message == WM_MOUSEWHEEL)
      return ::SendMessageW(self->view_, message, wparam, lparam);
    if (message == WM_COMMAND) {
      self->OnRowCommand(wparam, lparam);
      return 0;
    }
    if (message == WM_NCDESTROY)
      ::RemoveWindowSubclass(window, ContentProc, 19);
    return ::DefSubclassProc(window, message, wparam, lparam);
  }

  void ScrollRows() {
    for (const auto& row : rows_) {
      if (row.combo && ::SendMessageW(row.combo, CB_GETDROPPEDSTATE, 0, 0))
        ::SendMessageW(row.combo, CB_SHOWDROPDOWN, FALSE, 0);
    }
    // The labels and combo boxes share one parent, so they move together.
    ::SetWindowPos(content_, nullptr, 0, -scroll_, 0, 0,
                   SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  }

  void PositionRows() {
    RECT bounds{};
    ::GetClientRect(content_, &bounds);
    const int left = margin_;
    const int width = bounds.right - margin_ * 2;
    const int right = left + width;
    const int combo_left = right - combo_width_;
    const int reset_left = combo_left;
    const int value_left = reset_left + reset_width_ + control_gap_;
    const int switch_left = right - switch_width_;
    HDWP defer = ::BeginDeferWindowPos(static_cast<int>(rows_.size() * 5));
    for (const auto& row : rows_) {
      const int y = row.top;
      if (defer) {
        defer = ::DeferWindowPos(defer, row.label, nullptr, left, y,
                                 reset_left - left - gap_, row_height_,
                                 SWP_NOZORDER | SWP_NOACTIVATE);
        if (defer && row.combo)
          defer = ::DeferWindowPos(
              defer, row.combo, nullptr, combo_left, y + combo_top_padding_,
              combo_width_, combo_drop_height_, SWP_NOZORDER | SWP_NOACTIVATE);
        if (defer && row.reset)
          defer = ::DeferWindowPos(defer, row.reset, nullptr, reset_left,
                                   y + (row_height_ - control_height_) / 2,
                                   reset_width_, control_height_,
                                   SWP_NOZORDER | SWP_NOACTIVATE);
        if (defer && row.value_label)
          defer = ::DeferWindowPos(defer, row.value_label, nullptr, value_left,
                                   y, value_width_, row_height_,
                                   SWP_NOZORDER | SWP_NOACTIVATE);
        if (defer && row.toggle)
          defer = ::DeferWindowPos(defer, row.toggle, nullptr, switch_left,
                                   y + (row_height_ - control_height_) / 2,
                                   switch_width_, control_height_,
                                   SWP_NOZORDER | SWP_NOACTIVATE);
      }
    }
    if (defer)
      ::EndDeferWindowPos(defer);
    ::RedrawWindow(content_, nullptr, nullptr,
                   RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
  }

  std::wstring StateLabel(size_t row_index, size_t state) const {
    const auto& group = groups_[row_index];
    const auto& value =
        state < group.states.size() && !group.states[state].empty()
            ? group.states[state]
            : (group.options.size() > 1 ? group.options[state]
                                        : (state ? "On" : "Off"));
    return u8tow(value);
  }

  void UpdateRow(size_t index) {
    auto& row = rows_[index];
    const bool binary = weasel::SwitchStateCount(groups_[index]) == 2;
    const bool fixed = binary && row.selected >= 0;
    RECT former_combo_bounds{};
    const bool hiding_combo = fixed && ::IsWindowVisible(row.combo);
    if (hiding_combo) {
      ::GetWindowRect(row.combo, &former_combo_bounds);
      ::MapWindowPoints(HWND_DESKTOP, content_,
                        reinterpret_cast<POINT*>(&former_combo_bounds), 2);
    }
    if (::SendMessageW(row.combo, CB_GETCURSEL, 0, 0) != row.selected + 1)
      ::SendMessageW(row.combo, CB_SETCURSEL, row.selected + 1, 0);
    if (fixed)
      ::SendMessageW(row.combo, CB_SHOWDROPDOWN, FALSE, 0);
    ::ShowWindow(row.combo, fixed ? SW_HIDE : SW_SHOW);
    if (!binary)
      return;
    // The switch indicates whether a default is fixed, not the zero-based
    // Rime state index (for example, Chinese is state 0 but is still fixed).
    ::SendMessageW(row.toggle, BM_SETCHECK, fixed ? BST_CHECKED : BST_UNCHECKED,
                   0);
    if (fixed)
      ::SetWindowTextW(row.value_label,
                       StateLabel(index, row.selected).c_str());
    ::ShowWindow(row.toggle, fixed ? SW_SHOW : SW_HIDE);
    ::ShowWindow(row.value_label, fixed ? SW_SHOW : SW_HIDE);
    ::ShowWindow(row.reset, fixed ? SW_SHOW : SW_HIDE);
    if (hiding_combo)
      ::RedrawWindow(content_, &former_combo_bounds, nullptr,
                     RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
  }

  void OnRowCommand(WPARAM wparam, LPARAM lparam) {
    const int id = LOWORD(wparam);
    const int code = HIWORD(wparam);
    int index = -1;
    if (id >= 1700 && id < 1700 + static_cast<int>(rows_.size()) &&
        code == CBN_SELCHANGE) {
      index = id - 1700;
      rows_[index].selected = static_cast<int>(::SendMessageW(
                                  rows_[index].combo, CB_GETCURSEL, 0, 0)) -
                              1;
      UpdateRow(index);
      if (rows_[index].toggle && rows_[index].selected >= 0)
        ::SetFocus(rows_[index].toggle);
    } else if (id >= 1900 && id < 1900 + static_cast<int>(rows_.size()) &&
               code == BN_CLICKED) {
      index = id - 1900;
      rows_[index].selected = -1;
      UpdateRow(index);
      ::SetFocus(rows_[index].combo);
    } else if (id >= 2100 && id < 2100 + static_cast<int>(rows_.size()) &&
               code == BN_CLICKED) {
      index = id - 2100;
      rows_[index].selected = -1;
      UpdateRow(index);
      ::SetFocus(rows_[index].combo);
    }
  }

  LRESULT OnColor(UINT message, WPARAM wparam, LPARAM lparam, BOOL&) {
    if (message == WM_ERASEBKGND) {
      RECT bounds{};
      ::GetClientRect(m_hWnd, &bounds);
      ::FillRect(reinterpret_cast<HDC>(wparam), &bounds,
                 settings_theme::GetBrush(COLOR_BTNFACE));
      return 1;
    }
    HDC dc = reinterpret_cast<HDC>(wparam);
    const HWND control = reinterpret_cast<HWND>(lparam);
    ::SetTextColor(
        dc,
        settings_theme::GetColor(
            control && (::GetDlgCtrlID(control) == IDC_SWITCH_DEFAULT_NOTE ||
                        ::GetDlgCtrlID(control) == IDC_SWITCH_DEFAULT_HELP)
                ? COLOR_GRAYTEXT
                : COLOR_WINDOWTEXT));
    ::SetBkColor(dc, settings_theme::GetColor(COLOR_BTNFACE));
    return reinterpret_cast<LRESULT>(settings_theme::GetBrush(COLOR_BTNFACE));
  }

  LRESULT OnMouseWheel(UINT message, WPARAM wparam, LPARAM lparam, BOOL&) {
    return ::SendMessageW(view_, message, wparam, lparam);
  }

  LRESULT OnDrawItem(UINT, WPARAM, LPARAM lparam, BOOL& handled) {
    const auto* draw = reinterpret_cast<const DRAWITEMSTRUCT*>(lparam);
    if (draw && draw->CtlType == ODT_COMBOBOX) {
      settings_navigation::DrawComboItem(*draw);
      return TRUE;
    }
    handled = FALSE;
    return 0;
  }

  LRESULT OnMeasureItem(UINT, WPARAM, LPARAM lparam, BOOL& handled) {
    auto* measure = reinterpret_cast<MEASUREITEMSTRUCT*>(lparam);
    if (measure && measure->CtlType == ODT_COMBOBOX) {
      measure->itemHeight = settings_navigation::MeasureComboItemHeight(m_hWnd);
      return TRUE;
    }
    handled = FALSE;
    return 0;
  }

  LRESULT OnInit(UINT, WPARAM, LPARAM, BOOL&) {
    ::SetWindowTextW(
        m_hWnd, Localize(L"功能开关设置", L"功能開關設定", L"Function switches")
                    .c_str());
    ::SetDlgItemTextW(
        m_hWnd, IDC_SWITCH_DEFAULT_TITLE,
        Localize(L"设置打开方案时的功能状态", L"設定開啟方案時的功能狀態",
                 L"Switch states when opening this schema")
            .c_str());
    ::SetDlgItemTextW(
        m_hWnd, IDC_SWITCH_DEFAULT_HELP,
        Localize(L"保持原状态：不自动改变开关，原来开或关就继续保持。",
                 L"保持原狀態：不自動改變開關，原來開或關就繼續保持。",
                 L"Keep prior state: do not automatically change a switch.")
            .c_str());
    ::SetDlgItemTextW(m_hWnd, IDC_SWITCH_DEFAULT_NOTE,
                      Localize(L"确定后请在设置页点击“应用”生效。",
                               L"確定後請在設定頁點擊「套用」生效。",
                               L"Click Apply on the settings page after OK.")
                          .c_str());
    ::SetDlgItemTextW(m_hWnd, IDOK, Localize(L"确定", L"確定", L"OK").c_str());
    ::SetDlgItemTextW(m_hWnd, IDCANCEL,
                      Localize(L"取消", L"取消", L"Cancel").c_str());
    view_ = GetDlgItem(IDC_SWITCH_DEFAULT_VIEW);
    ::SetWindowLongPtrW(
        view_, GWL_EXSTYLE,
        ::GetWindowLongPtrW(view_, GWL_EXSTYLE) | WS_EX_CONTROLPARENT);
    ::SetWindowTheme(
        view_,
        settings_theme::Colors().dark ? L"DarkMode_Explorer" : L"Explorer",
        nullptr);
    ::SetWindowSubclass(view_, ViewProc, 17, reinterpret_cast<DWORD_PTR>(this));
    RECT dimensions{0, 0, 8, 20};
    ::MapDialogRect(m_hWnd, &dimensions);
    margin_ = dimensions.right;
    row_height_ = dimensions.bottom;
    RECT spacing{0, 0, 8, 4};
    ::MapDialogRect(m_hWnd, &spacing);
    gap_ = spacing.right;
    combo_top_padding_ = spacing.bottom;
    RECT combo_measure{0, 0, 96, 0};
    ::MapDialogRect(m_hWnd, &combo_measure);
    combo_width_ = combo_measure.right;
    combo_drop_height_ = row_height_ * 5;
    RECT control_measure{0, 0, 28, 14};
    ::MapDialogRect(m_hWnd, &control_measure);
    switch_width_ = control_measure.right;
    control_height_ = control_measure.bottom;
    RECT reset_measure{0, 0, 36, 0};
    ::MapDialogRect(m_hWnd, &reset_measure);
    reset_width_ = reset_measure.right;
    RECT value_measure{0, 0, 28, 0};
    ::MapDialogRect(m_hWnd, &value_measure);
    value_width_ = value_measure.right;
    RECT control_gap_measure{0, 0, 2, 0};
    ::MapDialogRect(m_hWnd, &control_gap_measure);
    control_gap_ = control_gap_measure.right;
    RECT bounds{};
    ::GetClientRect(view_, &bounds);
    const int visible_rows =
        std::clamp(static_cast<int>(groups_.size()), 3, 10);
    view_height_ = visible_rows == 10
                       ? bounds.bottom
                       : (std::min)(static_cast<int>(bounds.bottom),
                                    visible_rows * row_height_);
    const int height_reduction = bounds.bottom - view_height_;
    if (height_reduction > 0) {
      ::SetWindowPos(view_, nullptr, 0, 0, bounds.right, view_height_,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
      for (int id : {IDC_SWITCH_DEFAULT_NOTE, IDOK, IDCANCEL}) {
        HWND control = GetDlgItem(id);
        RECT position{};
        ::GetWindowRect(control, &position);
        ::MapWindowPoints(HWND_DESKTOP, m_hWnd,
                          reinterpret_cast<POINT*>(&position), 2);
        ::SetWindowPos(control, nullptr, position.left,
                       position.top - height_reduction, 0, 0,
                       SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
      }
      RECT window{};
      ::GetWindowRect(m_hWnd, &window);
      ::SetWindowPos(m_hWnd, nullptr, 0, 0, window.right - window.left,
                     window.bottom - window.top - height_reduction,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    settings_navigation::Round(
        view_, settings_navigation::ControlCornerDiameter(view_));
    content_height_ = static_cast<int>(groups_.size()) * row_height_;
    const int scrollbar_width = ::GetSystemMetrics(SM_CXVSCROLL);
    const bool needs_scrollbar = content_height_ > view_height_;
    content_ = ::CreateWindowExW(
        WS_EX_CONTROLPARENT, L"STATIC", L"",
        WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0,
        bounds.right - (needs_scrollbar ? scrollbar_width : 0),
        (std::max)(content_height_, view_height_), view_, nullptr,
        ::GetModuleHandleW(nullptr), nullptr);
    ::SetWindowSubclass(content_, ContentProc, 19,
                        reinterpret_cast<DWORD_PTR>(this));
    scrollbar_ = ::CreateWindowExW(
        0, L"SCROLLBAR", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | SBS_VERT,
        bounds.right - scrollbar_width, 0, scrollbar_width, view_height_, view_,
        reinterpret_cast<HMENU>(IDC_SWITCH_DEFAULT_SCROLL),
        ::GetModuleHandleW(nullptr), nullptr);
    ::SetWindowTheme(
        scrollbar_,
        settings_theme::Colors().dark ? L"DarkMode_Explorer" : L"Explorer",
        nullptr);
    HFONT font =
        reinterpret_cast<HFONT>(::SendMessageW(m_hWnd, WM_GETFONT, 0, 0));
    for (size_t i = 0; i < groups_.size(); ++i) {
      const auto& group = groups_[i];
      std::wstring label = u8tow(weasel::SwitchDisplayName(
          group, PRIMARYLANGID(GetThreadUILanguage()) != LANG_CHINESE));
      Row row;
      row.top = static_cast<int>(i) * row_height_;
      row.label = ::CreateWindowExW(
          0, L"STATIC", label.c_str(), WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
          0, 0, 1, 1, content_, nullptr, ::GetModuleHandleW(nullptr), nullptr);
      ::SendMessageW(row.label, WM_SETFONT, reinterpret_cast<WPARAM>(font),
                     TRUE);
      const size_t count = weasel::SwitchStateCount(group);
      const auto selected = values_->find(group.index);
      const int effective =
          selected == values_->end() ? group.reset : selected->second;
      row.selected = effective >= 0 && static_cast<size_t>(effective) < count
                         ? effective
                         : -1;
      row.initial = row.selected;
      const WORD combo_id = static_cast<WORD>(1700 + i);
      row.combo = ::CreateWindowExW(
          0, WC_COMBOBOXW, L"",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST |
              CBS_OWNERDRAWVARIABLE | CBS_HASSTRINGS,
          0, 0, 1, combo_drop_height_, content_,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(combo_id)),
          ::GetModuleHandleW(nullptr), nullptr);
      ::SendMessageW(row.combo, WM_SETFONT, reinterpret_cast<WPARAM>(font),
                     TRUE);
      ::SetWindowSubclass(row.combo, ComboProc, 18,
                          reinterpret_cast<DWORD_PTR>(this));
      const std::wstring inherit_text =
          Localize(L"保持原状态", L"保持原狀態", L"Keep prior state");
      ::SendMessageW(row.combo, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(inherit_text.c_str()));
      for (size_t state = 0; state < count; ++state) {
        const auto text = StateLabel(i, state);
        ::SendMessageW(row.combo, CB_ADDSTRING, 0,
                       reinterpret_cast<LPARAM>(text.c_str()));
      }
      ::SendMessageW(row.combo, CB_SETCURSEL, row.selected + 1, 0);
      if (count == 2) {
        const WORD reset_id = static_cast<WORD>(2100 + i);
        row.reset = ::CreateWindowExW(
            0, L"BUTTON", Localize(L"取消固定", L"取消固定", L"Unfix").c_str(),
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 1, 1,
            content_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(reset_id)),
            ::GetModuleHandleW(nullptr), nullptr);
        ::SendMessageW(row.reset, WM_SETFONT, reinterpret_cast<WPARAM>(font),
                       TRUE);
        ::SetWindowSubclass(row.reset, RowControlProc, 20,
                            reinterpret_cast<DWORD_PTR>(this));
        row.value_label = ::CreateWindowExW(
            0, L"STATIC", L"",
            WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE | SS_RIGHT, 0, 0, 1, 1,
            content_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(2300 + i)),
            ::GetModuleHandleW(nullptr), nullptr);
        ::SendMessageW(row.value_label, WM_SETFONT,
                       reinterpret_cast<WPARAM>(font), TRUE);
        const WORD toggle_id = static_cast<WORD>(1900 + i);
        row.toggle = ::CreateWindowExW(
            0, L"BUTTON", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 0, 0, 1, 1,
            content_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(toggle_id)),
            ::GetModuleHandleW(nullptr), nullptr);
        ::SetWindowSubclass(row.toggle, RowControlProc, 20,
                            reinterpret_cast<DWORD_PTR>(this));
        settings_navigation::StyleSwitch(content_, toggle_id);
      }
      rows_.push_back(row);
      UpdateRow(i);
    }
    SCROLLINFO info{sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS};
    info.nMin = 0;
    info.nMax = (std::max)(0, content_height_ - 1);
    info.nPage = view_height_;
    ::SetScrollInfo(scrollbar_, SB_CTL, &info, TRUE);
    ::ShowWindow(scrollbar_,
                 content_height_ > view_height_ ? SW_SHOW : SW_HIDE);
    PositionRows();
    for (size_t i = 0; i < rows_.size(); ++i) {
      settings_navigation::StyleCombo(content_, static_cast<WORD>(1700 + i));
      if (rows_[i].reset)
        settings_navigation::StyleActionButton(
            content_, static_cast<WORD>(2100 + i),
            settings_navigation::ToggleState::Background::Window);
    }
    settings_navigation::StyleActionButton(
        m_hWnd, IDOK, settings_navigation::ToggleState::Background::ButtonFace);
    settings_navigation::StyleActionButton(
        m_hWnd, IDCANCEL,
        settings_navigation::ToggleState::Background::ButtonFace);
    CenterWindow(GetParent());
    return TRUE;
  }

  LRESULT OnOK(WORD, WORD, HWND, BOOL&) {
    for (size_t i = 0; i < groups_.size(); ++i) {
      const int selected = rows_[i].selected;
      if (selected == rows_[i].initial)
        continue;
      if (selected == groups_[i].reset)
        values_->erase(groups_[i].index);
      else
        (*values_)[groups_[i].index] = selected;
    }
    EndDialog(IDOK);
    return 0;
  }
  LRESULT OnCancel(WORD, WORD, HWND, BOOL&) {
    EndDialog(IDCANCEL);
    return 0;
  }

  const std::vector<weasel::SwitchGroup>& groups_;
  std::map<int, int>* values_;
  HWND view_ = nullptr;
  HWND content_ = nullptr;
  HWND scrollbar_ = nullptr;
  std::vector<Row> rows_;
  int margin_ = 0;
  int row_height_ = 0;
  int gap_ = 0;
  int combo_top_padding_ = 0;
  int combo_width_ = 0;
  int combo_drop_height_ = 0;
  int switch_width_ = 0;
  int reset_width_ = 0;
  int value_width_ = 0;
  int control_height_ = 0;
  int control_gap_ = 0;
  int view_height_ = 0;
  int content_height_ = 0;
  int scroll_ = 0;
  int wheel_remainder_ = 0;
};

struct UpdateSelection {
  bool scheme = false;
  bool model = false;
};

std::wstring BuiltInUpdateSource(const std::string& id) {
  static const std::map<std::string, const wchar_t*> repositories = {
      {"bopomofo", L"rime-bopomofo"},
      {"bopomofo_express", L"rime-bopomofo"},
      {"bopomofo_tw", L"rime-bopomofo"},
      {"detenele", L"rime-bopomofo"},
      {"cangjie5", L"rime-cangjie"},
      {"cangjie5_express", L"rime-cangjie"},
      {"luna_pinyin", L"rime-luna-pinyin"},
      {"luna_pinyin_fluency", L"rime-luna-pinyin"},
      {"luna_pinyin_simp", L"rime-luna-pinyin"},
      {"luna_pinyin_tw", L"rime-luna-pinyin"},
      {"luna_quanpin", L"rime-luna-pinyin"},
      {"stroke", L"rime-stroke"},
      {"terra_pinyin", L"rime-terra-pinyin"},
      {"terra_pinyin_12345", L"rime-terra-pinyin"},
      {"pinyin_simp", L"rime-pinyin-simp"},
  };
  const auto source = repositories.find(id);
  return source == repositories.end()
             ? std::wstring()
             : std::wstring(L"https://raw.githubusercontent.com/rime/") +
                   source->second + L"/HEAD/" + u8tow(id) + L".schema.yaml";
}

std::wstring ComparableSchemeVersion(std::wstring version) {
  if (std::count(version.begin(), version.end(), L'-') == 2)
    std::replace(version.begin(), version.end(), L'-', L'.');
  if (std::count(version.begin(), version.end(), L'.') == 1)
    version += L".0";
  return version;
}

class PackageUpdateDialog : public CDialogImpl<PackageUpdateDialog> {
 public:
  enum { IDD = IDD_PACKAGE_UPDATES };

  PackageUpdateDialog(const WanxiangUpdateManager::Result& result,
                      const std::wstring& report)
      : result_(result), report_(report) {}

  BEGIN_MSG_MAP(PackageUpdateDialog)
  MESSAGE_HANDLER(WM_INITDIALOG, OnInitDialog)
  MESSAGE_HANDLER(WM_ERASEBKGND, OnThemeColor)
  MESSAGE_HANDLER(WM_CTLCOLORDLG, OnThemeColor)
  MESSAGE_HANDLER(WM_CTLCOLORSTATIC, OnThemeColor)
  MESSAGE_HANDLER(WM_CTLCOLOREDIT, OnThemeColor)
  MESSAGE_HANDLER(WM_CTLCOLORBTN, OnThemeColor)
  COMMAND_HANDLER(IDC_UPDATE_SCHEME, BN_CLICKED, OnSelectionChanged)
  COMMAND_HANDLER(IDC_UPDATE_MODEL, BN_CLICKED, OnSelectionChanged)
  COMMAND_ID_HANDLER(IDOK, OnOK)
  COMMAND_ID_HANDLER(IDCANCEL, OnCancel)
  END_MSG_MAP()

  const UpdateSelection& selection() const { return selection_; }

 private:
  void MoveControl(int id, int left, int top, int width, int height) {
    RECT rectangle = {left, top, left + width, top + height};
    ::MapDialogRect(m_hWnd, &rectangle);
    ::SetWindowPos(GetDlgItem(id), nullptr, rectangle.left, rectangle.top,
                   rectangle.right - rectangle.left,
                   rectangle.bottom - rectangle.top,
                   SWP_NOZORDER | SWP_NOACTIVATE);
  }

  void ResizeClient(int width, int height) {
    RECT window = {};
    RECT client = {};
    RECT desired = {0, 0, width, height};
    ::GetWindowRect(m_hWnd, &window);
    ::GetClientRect(m_hWnd, &client);
    ::MapDialogRect(m_hWnd, &desired);
    ::SetWindowPos(
        m_hWnd, nullptr, 0, 0,
        desired.right + (window.right - window.left) - client.right,
        desired.bottom + (window.bottom - window.top) - client.bottom,
        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
  }

  LRESULT OnThemeColor(UINT message, WPARAM w, LPARAM, BOOL&) {
    if (message == WM_ERASEBKGND) {
      RECT bounds{};
      ::GetClientRect(m_hWnd, &bounds);
      ::FillRect(reinterpret_cast<HDC>(w), &bounds,
                 settings_theme::GetBrush(COLOR_BTNFACE));
      return 1;
    }
    HDC dc = reinterpret_cast<HDC>(w);
    ::SetTextColor(dc, settings_theme::GetColor(COLOR_WINDOWTEXT));
    ::SetBkColor(dc, settings_theme::GetColor(COLOR_BTNFACE));
    ::SetBkMode(dc, TRANSPARENT);
    return reinterpret_cast<LRESULT>(settings_theme::GetBrush(COLOR_BTNFACE));
  }

  LRESULT OnInitDialog(UINT, WPARAM, LPARAM, BOOL&) {
    HWND scheme = GetDlgItem(IDC_UPDATE_SCHEME);
    HWND model = GetDlgItem(IDC_UPDATE_MODEL);
    ::ShowWindow(GetDlgItem(IDC_UPDATE_SCHEME_GROUP),
                 result_.scheme_update_available ? SW_SHOW : SW_HIDE);
    ::ShowWindow(scheme, result_.scheme_update_available ? SW_SHOW : SW_HIDE);
    ::ShowWindow(GetDlgItem(IDC_UPDATE_MODEL_GROUP),
                 result_.model_update_available ? SW_SHOW : SW_HIDE);
    ::ShowWindow(model, result_.model_update_available ? SW_SHOW : SW_HIDE);
    if (result_.scheme_update_available) {
      wchar_t label[192] = {};
      const auto scheme_name =
          result_.edition == WanxiangUpdateManager::SchemeEdition::Base
              ? Localize(L"万象拼音 Base", L"萬象拼音 Base", L"Wanxiang Base")
              : Localize(L"万象拼音 Lite", L"萬象拼音 Lite", L"Wanxiang Lite");
      swprintf_s(label, L"%s · %s → %s · %s", scheme_name.c_str(),
                 result_.installed_scheme_version.c_str(),
                 result_.latest_tag.c_str(),
                 result_.latest_scheme_from_cnb
                     ? Localize(L"CNB 国内源", L"CNB 國內來源", L"CNB").c_str()
                     : L"GitHub");
      ::SetWindowTextW(scheme, label);
      ::SendMessageW(scheme, BM_SETCHECK, BST_CHECKED, 0);
    }
    ::SetDlgItemTextW(m_hWnd, IDC_UPDATE_RESULTS, report_.c_str());
    MoveControl(IDC_UPDATE_RESULTS, 14, 27, 372, 82);
    int next_row = 115;
    if (result_.scheme_update_available) {
      MoveControl(IDC_UPDATE_SCHEME_GROUP, 14, next_row, 372, 36);
      MoveControl(IDC_UPDATE_SCHEME, 24, next_row + 12, 350, 16);
      next_row += 40;
    }
    if (result_.model_update_available) {
      MoveControl(IDC_UPDATE_MODEL_GROUP, 14, next_row, 372, 36);
      MoveControl(IDC_UPDATE_MODEL, 24, next_row + 12, 350, 16);
      next_row += 40;
    }
    if (result_.model_update_available) {
      wchar_t size[128] = {};
      swprintf_s(size,
                 Localize(L"万象简体 LTS 语法模型 · %.1f MB",
                          L"萬象簡體 LTS 語法模型 · %.1f MB",
                          L"Wanxiang Simplified LTS grammar model · %.1f MB")
                     .c_str(),
                 result_.latest_model_size / 1000000.0);
      ::SetWindowTextW(model, size);
      ::SendMessageW(model, BM_SETCHECK, BST_CHECKED, 0);
    }
    if (result_.scheme_update_available) {
      MoveControl(IDC_UPDATE_SUMMARY, 18, next_row, 364, 20);
      next_row += 22;
      ::SetDlgItemTextW(
          m_hWnd, IDC_UPDATE_SUMMARY,
          Localize(L"保留并备份用户文件；多项更新全部安装后仅部署一次。",
                   L"保留並備份使用者檔案；多項更新全部安裝後僅部署一次。",
                   L"User files are backed up. When both are "
                   L"selected, deploy once after both install.")
              .c_str());
    } else {
      ::ShowWindow(GetDlgItem(IDC_UPDATE_SUMMARY), SW_HIDE);
    }
    MoveControl(IDOK, 218, next_row + 4, 92, 18);
    MoveControl(IDCANCEL, 316, next_row + 4, 72, 18);
    ResizeClient(400, next_row + 32);
    if (!result_.update_available) {
      ::ShowWindow(GetDlgItem(IDOK), SW_HIDE);
      ::SetDlgItemTextW(m_hWnd, IDCANCEL,
                        Localize(L"关闭", L"關閉", L"Close").c_str());
    }
    for (WORD id : {IDC_UPDATE_SCHEME, IDC_UPDATE_MODEL})
      settings_navigation::StyleCheckbox(
          m_hWnd, id, settings_navigation::ToggleState::Background::ButtonFace);
    for (WORD id : {IDC_UPDATE_SCHEME_GROUP, IDC_UPDATE_MODEL_GROUP})
      settings_navigation::StyleGroupBox(m_hWnd, id);
    for (WORD id : {IDOK, IDCANCEL})
      settings_navigation::StyleActionButton(
          m_hWnd, id, settings_navigation::ToggleState::Background::ButtonFace);
    settings_theme::Update(m_hWnd);
    UpdateButton();
    CenterWindow(GetParent());
    return TRUE;
  }

  LRESULT OnSelectionChanged(WORD, WORD, HWND, BOOL&) {
    UpdateButton();
    return 0;
  }

  void UpdateButton() {
    const bool scheme_selected =
        result_.scheme_update_available &&
        ::SendDlgItemMessageW(m_hWnd, IDC_UPDATE_SCHEME, BM_GETCHECK, 0, 0) ==
            BST_CHECKED;
    const bool model_selected =
        result_.model_update_available &&
        ::SendDlgItemMessageW(m_hWnd, IDC_UPDATE_MODEL, BM_GETCHECK, 0, 0) ==
            BST_CHECKED;
    const int count =
        static_cast<int>(scheme_selected) + static_cast<int>(model_selected);
    ::EnableWindow(GetDlgItem(IDOK), count != 0);
    ::SetWindowTextW(
        GetDlgItem(IDOK),
        (count ? Localize(L"更新所选（", L"更新所選（", L"Update selected (") +
                     std::to_wstring(count) + Localize(L"）", L"）", L")")
               : Localize(L"更新所选", L"更新所選", L"Update selected"))
            .c_str());
  }

  LRESULT OnOK(WORD, WORD, HWND, BOOL&) {
    selection_.scheme = result_.scheme_update_available &&
                        ::SendDlgItemMessageW(m_hWnd, IDC_UPDATE_SCHEME,
                                              BM_GETCHECK, 0, 0) == BST_CHECKED;
    selection_.model = ::SendDlgItemMessageW(m_hWnd, IDC_UPDATE_MODEL,
                                             BM_GETCHECK, 0, 0) == BST_CHECKED;
    if (selection_.scheme || selection_.model)
      EndDialog(IDOK);
    return 0;
  }

  LRESULT OnCancel(WORD, WORD, HWND, BOOL&) {
    EndDialog(IDCANCEL);
    return 0;
  }

  WanxiangUpdateManager::Result result_;
  std::wstring report_;
  UpdateSelection selection_;
};
}  // namespace

SwitcherSettingsDialog::SwitcherSettingsDialog(RimeSwitcherSettings* settings)
    : settings_(settings), loaded_(false), modified_(false) {
  api_ = (RimeLeversApi*)rime_get_api()->find_module("levers")->get_api();
}

SwitcherSettingsDialog::~SwitcherSettingsDialog() {}

std::wstring SwitcherSettingsDialog::LocalText(const wchar_t* simplified,
                                               const wchar_t* traditional,
                                               const wchar_t* english) const {
  return Localize(simplified, traditional, english);
}

bool SwitcherSettingsDialog::LoadInputMode(std::wstring* mode) const {
  const auto user = WeaselUserDataPath() / L"wanxiang_lite.custom.yaml";
  const auto bundled =
      WeaselSharedDataPath() / L"custom" / L"wanxiang_lite.custom.yaml";
  std::string text;
  if (!ReadFile(user, &text) && !ReadFile(bundled, &text)) {
    *mode = L"全拼";
    return true;
  }
  std::smatch match;
  if (!std::regex_search(
          text, match,
          std::regex("(?:^|\\n)[ \\t]*-[ \\t]*wanxiang_algebra:/lite/"
                     "([^\\s#]+)")))
    return false;
  *mode = u8tow(match[1].str());
  return true;
}

bool SwitcherSettingsDialog::SaveInputMode(const std::wstring& mode,
                                           std::wstring* error) const {
  struct PreparedFile {
    std::filesystem::path destination;
    std::filesystem::path temporary;
    std::filesystem::path backup;
    bool had_destination = false;
    bool committed = false;
  };
  std::vector<PreparedFile> prepared;
  const auto discard_prepared = [&]() {
    for (const auto& item : prepared) {
      std::error_code ignored;
      std::filesystem::remove(item.temporary, ignored);
    }
  };
  const auto user = WeaselUserDataPath();
  const auto bundled = WeaselSharedDataPath() / L"custom";
  const auto suffix =
      L".weasel-mode-" + std::to_wstring(::GetCurrentProcessId());
  const auto replacement = wtou8(mode);
  std::error_code file_error;
  std::filesystem::create_directories(user, file_error);
  if (file_error) {
    *error = LocalText(L"无法访问用户文件夹。", L"無法存取使用者資料夾。",
                       L"The user folder is unavailable.");
    return false;
  }

  for (const auto& file : kModeFiles) {
    PreparedFile item;
    item.destination = user / file.name;
    item.temporary = item.destination.wstring() + suffix + L".tmp";
    item.backup = item.destination.wstring() + suffix + L".bak";
    item.had_destination =
        std::filesystem::exists(item.destination, file_error);
    if (file_error) {
      discard_prepared();
      *error = LocalText(L"无法检查现有万象配置。", L"無法檢查現有萬象設定。",
                         L"Cannot inspect the existing Wanxiang settings.");
      return false;
    }
    const auto source =
        item.had_destination ? item.destination : bundled / file.name;
    std::string text;
    if (!ReadFile(source, &text)) {
      discard_prepared();
      *error = LocalText(L"安装包缺少万象拼音方式模板，请重新安装后再试。",
                         L"安裝包缺少萬象拼音方式範本，請重新安裝後再試。",
                         L"The Wanxiang input-mode templates are missing. "
                         L"Reinstall Weasel and try again.");
      return false;
    }
    const std::regex expression(file.expression);
    if (!std::regex_search(text, expression)) {
      discard_prepared();
      *error = LocalText(L"现有万象配置无法识别，未修改用户文件。",
                         L"現有萬象設定無法識別，未修改使用者檔案。",
                         L"The existing Wanxiang settings are not recognized; "
                         L"no user file was changed.");
      return false;
    }
    text = std::regex_replace(text, expression, "$1" + replacement,
                              std::regex_constants::format_first_only);
    if (!WriteFile(item.temporary, text)) {
      std::error_code ignored;
      std::filesystem::remove(item.temporary, ignored);
      discard_prepared();
      *error = LocalText(L"无法在用户文件夹中准备新配置。",
                         L"無法在使用者資料夾中準備新設定。",
                         L"Cannot prepare settings in the user folder.");
      return false;
    }
    prepared.push_back(std::move(item));
  }

  for (auto& item : prepared) {
    if (item.had_destination) {
      std::filesystem::rename(item.destination, item.backup, file_error);
      if (file_error)
        break;
    }
    std::filesystem::rename(item.temporary, item.destination, file_error);
    if (file_error) {
      if (item.had_destination) {
        std::error_code ignored;
        std::filesystem::rename(item.backup, item.destination, ignored);
      }
      break;
    }
    item.committed = true;
  }
  if (file_error) {
    for (auto iterator = prepared.rbegin(); iterator != prepared.rend();
         ++iterator) {
      std::error_code ignored;
      if (iterator->committed) {
        std::filesystem::remove(iterator->destination, ignored);
        if (iterator->had_destination)
          std::filesystem::rename(iterator->backup, iterator->destination,
                                  ignored);
      }
      std::filesystem::remove(iterator->temporary, ignored);
    }
    *error = LocalText(L"保存拼音方式失败，原配置已经恢复。",
                       L"儲存拼音方式失敗，原設定已經恢復。",
                       L"Saving the input mode failed; original settings were "
                       L"restored.");
    return false;
  }
  for (const auto& item : prepared) {
    std::error_code ignored;
    std::filesystem::remove(item.backup, ignored);
  }
  return true;
}

int SwitcherSettingsDialog::LoadUpdateFrequency(
    const std::string& schema_id) const {
  return static_cast<int>(WanxiangUpdateManager::LoadFrequency(schema_id));
}

bool SwitcherSettingsDialog::SaveUpdateFrequency(const std::string& schema_id,
                                                 int frequency) const {
  return WanxiangUpdateManager::SaveFrequency(
      schema_id, static_cast<WanxiangUpdateManager::Frequency>(frequency));
}

std::wstring SwitcherSettingsDialog::UpdateFrequencyText(int frequency) const {
  switch (frequency) {
    case kUpdateSmart:
      return LocalText(L"智能检查更新", L"智慧檢查更新",
                       L"Smart update checks");
    case kUpdateDaily:
      return LocalText(L"每天检查更新", L"每天檢查更新", L"Check daily");
    case kUpdateMonthly:
      return LocalText(L"每月检查更新", L"每月檢查更新", L"Check monthly");
    case kUpdateDisabled:
      return LocalText(L"关闭自动检查", L"關閉自動檢查",
                       L"No automatic checks");
    default:
      return LocalText(L"每周检查更新", L"每週檢查更新", L"Check weekly");
  }
}

bool SwitcherSettingsDialog::ConfirmDiscardChanges() {
  if (!HasPendingChanges())
    return true;
  const std::wstring message =
      LocalText(L"存在尚未应用的设置或语法模型更改。关闭并恢复到应用前状态吗？",
                L"存在尚未套用的設定或語法模型變更。關閉並恢復到套用前狀態嗎？",
                L"Some settings or grammar model changes have not been "
                L"applied. Close and "
                L"restore the previous state?");
  return ::MessageBoxW(
             m_hWnd, message.c_str(),
             LocalText(L"放弃更改", L"放棄變更", L"Discard changes").c_str(),
             MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
}

bool SwitcherSettingsDialog::HasSchemaSelectionChanges() const {
  return std::any_of(schemas_.begin(), schemas_.end(), [](const auto& schema) {
    return schema.enabled != schema.initial_enabled;
  });
}

bool SwitcherSettingsDialog::HasPendingChanges() const {
  return HasSchemaSelectionChanges() || input_mode_modified_ ||
         update_frequency_modified_ ||
         switch_defaults_ != initial_switch_defaults_ ||
         pending_model_action_ != PendingModelAction::None;
}

void SwitcherSettingsDialog::UpdateApplyButton() {
  if (apply_operation_)
    return;
  const bool pending = HasPendingChanges();
  settings_navigation::SetUnappliedChanges(
      m_hWnd, settings_navigation::Page::Input, pending);
  ::EnableWindow(GetDlgItem(IDOK),
                 !combined_update_pending_ && !scheme_update_operation_ &&
                     settings_navigation::HasAnyUnappliedChanges());
}

void SwitcherSettingsDialog::DiscardPendingModel() {
  if (pending_model_action_ == PendingModelAction::None)
    return;
  if (pending_model_action_ == PendingModelAction::Install) {
    std::wstring error;
    if (!model_manager_.Rollback(&error)) {
      LOG(ERROR) << "Unable to roll back an unapplied Wanxiang model: "
                 << wtou8(error);
    }
  }
  pending_model_action_ = PendingModelAction::None;
  model_operation_failed_ = false;
}

bool SwitcherSettingsDialog::RestorePersistedSettings() {
  bool restored = RestoreSwitchFiles();
  std::wstring error;
  if (input_mode_modified_ && !SaveInputMode(initial_input_mode_, &error)) {
    LOG(ERROR) << "Unable to restore the previous Wanxiang input mode: "
               << wtou8(error);
    restored = false;
  }
  if (update_frequency_modified_ &&
      !SaveUpdateFrequency("wanxiang_lite", initial_update_frequency_)) {
    LOG(ERROR) << "Unable to restore the previous Wanxiang update frequency.";
    restored = false;
  }
  const bool schema_selection_modified = HasSchemaSelectionChanges();
  if (settings_ && schema_selection_modified) {
    std::vector<const char*> original_selection;
    for (const auto& schema : schemas_) {
      if (schema.initial_enabled)
        original_selection.push_back(schema.id.c_str());
    }
    api_->select_schemas(settings_, original_selection.data(),
                         static_cast<int>(original_selection.size()));
    if (!api_->save_settings(
            reinterpret_cast<RimeCustomSettings*>(settings_))) {
      LOG(ERROR) << "Unable to restore the previous schema selection.";
      restored = false;
    }
  }
  return restored;
}

void SwitcherSettingsDialog::CommitAppliedBaseline() {
  for (auto& schema : schemas_)
    schema.initial_enabled = schema.enabled;
  initial_input_mode_ = selected_input_mode_;
  initial_update_frequency_ = selected_update_frequency_;
  initial_switch_defaults_ = switch_defaults_;
  written_switch_files_.clear();
}

bool SwitcherSettingsDialog::RestoreSwitchFiles() {
  bool restored = true;
  for (const auto& [schema_id, snapshot] : written_switch_files_) {
    const auto path = WeaselUserDataPath() / u8tow(schema_id + ".custom.yaml");
    if (snapshot.existed ? !WriteSwitchFile(path, snapshot.bytes)
                         : !::DeleteFileW(path.c_str())) {
      LOG(ERROR) << "Unable to restore switch defaults for " << schema_id;
      restored = false;
    }
  }
  if (restored)
    written_switch_files_.clear();
  return restored;
}

bool SwitcherSettingsDialog::SavePendingSwitchDefaults(std::wstring* error) {
  for (const auto& [schema_id, after] : switch_defaults_) {
    const auto initial = initial_switch_defaults_.find(schema_id);
    if (initial != initial_switch_defaults_.end() && initial->second == after)
      continue;
    if (schema_id.empty() || schema_id.find_first_not_of(
                                 "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRS"
                                 "TUVWXYZ0123456789_-") != std::string::npos) {
      *error = LocalText(L"输入方案标识无效。", L"輸入方案識別碼無效。",
                         L"Invalid schema identifier.");
      return false;
    }
    const auto path = WeaselUserDataPath() / u8tow(schema_id + ".custom.yaml");
    std::error_code filesystem_error;
    const bool existed = std::filesystem::exists(path, filesystem_error);
    std::string original;
    if (filesystem_error || (existed && !ReadFile(path, &original))) {
      *error =
          LocalText(L"无法读取方案的自定义配置。", L"無法讀取方案的自訂設定。",
                    L"Cannot read the schema custom configuration.");
      return false;
    }
    const auto before = initial == initial_switch_defaults_.end()
                            ? std::map<int, int>{}
                            : initial->second;
    if (ReadSwitchDefaults(path) != before) {
      *error = LocalText(
          L"方案配置已被其他程序更改，请重新打开开关设置。",
          L"方案設定已被其他程式變更，請重新開啟開關設定。",
          L"The schema configuration changed. Reopen switch defaults.");
      return false;
    }
    std::string updated;
    if (!RewriteSwitchDefaults(original, before, after, &updated) ||
        !WriteSwitchFile(path, updated)) {
      *error =
          LocalText(L"无法安全保存开关默认值。", L"無法安全儲存開關預設值。",
                    L"Cannot safely save switch defaults.");
      return false;
    }
    written_switch_files_[schema_id] = {existed, std::move(original)};
  }
  return true;
}

void SwitcherSettingsDialog::Populate() {
  if (!settings_)
    return;
  loaded_ = false;
  schemas_.clear();

  RimeSchemaList available = {0};
  api_->get_available_schema_list(settings_, &available);
  RimeSchemaList selected = {0};
  api_->get_selected_schema_list(settings_, &selected);

  std::set<std::string> selected_ids;
  for (size_t i = 0; i < selected.size; ++i) {
    if (selected.list[i].schema_id)
      selected_ids.emplace(selected.list[i].schema_id);
  }

  std::set<RimeSchemaInfo*> recruited;
  const auto append_schema = [&](RimeSchemaListItem& item) {
    auto* info = reinterpret_cast<RimeSchemaInfo*>(item.reserved);
    if (!info || recruited.find(info) != recruited.end())
      return;
    recruited.insert(info);
    SchemaEntry entry;
    entry.info = info;
    entry.id = item.schema_id ? item.schema_id : "";
    entry.name = u8tow(item.name ? item.name : entry.id.c_str());
    entry.enabled = selected_ids.find(entry.id) != selected_ids.end();
    entry.initial_enabled = entry.enabled;
    schemas_.push_back(std::move(entry));
  };

  for (size_t i = 0; i < selected.size; ++i) {
    if (!selected.list[i].schema_id)
      continue;
    for (size_t j = 0; j < available.size; ++j) {
      if (available.list[j].schema_id &&
          !strcmp(available.list[j].schema_id, selected.list[i].schema_id)) {
        append_schema(available.list[j]);
        break;
      }
    }
  }
  for (size_t i = 0; i < available.size; ++i)
    append_schema(available.list[i]);

  RebuildList();
  loaded_ = true;
  modified_ = false;
}

void SwitcherSettingsDialog::RebuildList() {
  loaded_ = false;
  schema_list_.DeleteAllItems();
  int row = 0;
  for (size_t i = 0; i < schemas_.size(); ++i) {
    const auto& schema = schemas_[i];
    schema_list_.AddItem(row, 0, schema.name.c_str());
    schema_list_.SetItemData(row, static_cast<DWORD_PTR>(i));
    schema_list_.SetCheckState(row, schema.enabled ? TRUE : FALSE);
    ++row;
  }
  loaded_ = true;

  if (schema_list_.GetItemCount() > 0) {
    schema_list_.SelectItem(0);
    ShowDetails(static_cast<size_t>(schema_list_.GetItemData(0)));
  } else {
    selected_schema_ = static_cast<size_t>(-1);
    selected_schema_uses_model_ = false;
    settings_navigation::SetMissingModelHint(m_hWnd, false);
    ::SetDlgItemTextW(m_hWnd, IDC_SCHEMA_DETAIL_NAME, L"");
    ::SetDlgItemTextW(m_hWnd, IDC_SCHEMA_DETAIL_VERSION, L"");
    ::SetDlgItemTextW(m_hWnd, IDC_SCHEMA_DESCRIPTION, L"");
    ::SetDlgItemTextW(m_hWnd, IDC_SCHEMA_PROJECT_LINKS, L"");
    ::SetDlgItemTextW(m_hWnd, IDC_SCHEMA_AUTHOR, L"");
    ::ShowWindow(GetDlgItem(IDC_SCHEMA_DETAIL_VERSION), SW_HIDE);
    ::ShowWindow(GetDlgItem(IDC_SCHEMA_PROJECT_LINKS), SW_HIDE);
    ::ShowWindow(GetDlgItem(IDC_SCHEMA_AUTHOR), SW_HIDE);
    ::ShowWindow(GetDlgItem(IDC_SCHEMA_UPDATE_SETTINGS), SW_HIDE);
    ::ShowWindow(GetDlgItem(IDC_SCHEMA_RESTORE_PACKAGE), SW_HIDE);
    ::ShowWindow(GetDlgItem(IDC_INPUT_MODE), SW_HIDE);
    ShowModelControls(false);
  }
}

void SwitcherSettingsDialog::ShowDetails(size_t index) {
  if (index >= schemas_.size())
    return;
  selected_schema_ = index;
  const auto& schema = schemas_[index];
  if (HWND defaults = GetDlgItem(IDC_SWITCH_DEFAULT_ENTRY))
    ::EnableWindow(
        defaults, !weasel::LoadSwitchGroups(rime_get_api(), schema.id).empty());
  const bool lite = schema.id == "wanxiang_lite";
  const bool base = schema.id == "wanxiang";
  auto* rime_api = rime_get_api();
  RimeConfig config{};
  std::string schema_version;
  if (rime_api->schema_open(schema.id.c_str(), &config)) {
    selected_schema_uses_model_ =
        weasel::SwitchConfigString(rime_api, &config, "grammar/language") ==
        WanxiangModelManager::kGrammarLanguage;
    if (base)
      schema_version =
          weasel::SwitchConfigString(rime_api, &config, "schema/version");
    rime_api->config_close(&config);
  } else {
    // The bundled Lite scheme is selectable before its first deployment.
    selected_schema_uses_model_ = lite;
  }
  std::wstring version;
  if (lite) {
    version = WanxiangUpdateManager::LoadInstalledSchemeVersion();
  } else if (base) {
    version = WanxiangUpdateManager::LoadBaseSchemeVersion();
    if (version.empty())
      version = u8tow(schema_version);
  }
  ::SetDlgItemTextW(m_hWnd, IDC_SCHEMA_DETAIL_NAME, schema.name.c_str());
  ::SetDlgItemTextW(m_hWnd, IDC_SCHEMA_DETAIL_VERSION, version.c_str());
  HWND name_control = GetDlgItem(IDC_SCHEMA_DETAIL_NAME);
  HWND version_control = GetDlgItem(IDC_SCHEMA_DETAIL_VERSION);
  CRect name_rect;
  ::GetWindowRect(name_control, &name_rect);
  ::MapWindowPoints(HWND_DESKTOP, m_hWnd, reinterpret_cast<POINT*>(&name_rect),
                    2);
  HDC header_dc = ::GetDC(name_control);
  HFONT header_font =
      reinterpret_cast<HFONT>(::SendMessageW(name_control, WM_GETFONT, 0, 0));
  const HGDIOBJ old_header_font =
      header_font ? ::SelectObject(header_dc, header_font) : nullptr;
  SIZE name_size = {};
  ::GetTextExtentPoint32W(header_dc, schema.name.c_str(),
                          static_cast<int>(schema.name.size()), &name_size);
  SIZE version_size = {};
  ::GetTextExtentPoint32W(header_dc, version.c_str(),
                          static_cast<int>(version.size()), &version_size);
  if (old_header_font)
    ::SelectObject(header_dc, old_header_font);
  ::ReleaseDC(name_control, header_dc);
  RECT spacing = {0, 0, 4, 0};
  ::MapDialogRect(m_hWnd, &spacing);
  const int gap = spacing.right;
  int name_area_right = input_mode_base_rect_.left;
  if (HWND defaults_button = GetDlgItem(IDC_SWITCH_DEFAULT_ENTRY)) {
    CRect mode_rect = input_mode_base_rect_;
    RECT card_rect{},
        button_size{0, 0, settings_navigation::kSecondaryButtonWidthDlu,
                    settings_navigation::kButtonHeightDlu};
    ::GetWindowRect(GetDlgItem(IDC_SCHEMA_DETAIL_GROUP), &card_rect);
    ::MapWindowPoints(HWND_DESKTOP, m_hWnd,
                      reinterpret_cast<POINT*>(&card_rect), 2);
    ::MapDialogRect(m_hWnd, &button_size);
    const int card_inset = card_rect.right - mode_rect.right;
    const int button_right =
        lite ? mode_rect.left - gap * 2 : card_rect.right - card_inset;
    const int button_left = button_right - button_size.right;
    name_area_right = button_left - gap;
    RECT current{};
    ::GetWindowRect(defaults_button, &current);
    ::MapWindowPoints(HWND_DESKTOP, m_hWnd, reinterpret_cast<POINT*>(&current),
                      2);
    if (current.left != button_left || current.top != mode_rect.top ||
        current.right - current.left != button_size.right ||
        current.bottom - current.top != button_size.bottom) {
      ::SetWindowRgn(defaults_button, nullptr, FALSE);
      ::SetWindowPos(defaults_button, nullptr, button_left, mode_rect.top,
                     button_size.right, button_size.bottom,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
      settings_navigation::StyleActionButton(
          m_hWnd, IDC_SWITCH_DEFAULT_ENTRY,
          settings_navigation::ToggleState::Background::Window);
    }
  }
  const int version_width = static_cast<int>(version_size.cx);
  const int maximum_name_width = static_cast<int>(
      name_area_right - name_rect.left - version_width - gap * 2);
  const int name_width = (std::max)(
      1, (std::min)(static_cast<int>(name_size.cx), maximum_name_width));
  ::SetWindowPos(name_control, nullptr, name_rect.left, name_rect.top,
                 name_width, name_rect.Height(), SWP_NOZORDER | SWP_NOACTIVATE);
  ::SetWindowPos(version_control, nullptr, name_rect.left + name_width + gap,
                 name_rect.top, version_width, name_rect.Height(),
                 SWP_NOZORDER | SWP_NOACTIVATE);
  ::ShowWindow(version_control, version.empty() ? SW_HIDE : SW_SHOW);

  std::string details;
  if (const char* description = api_->get_schema_description(schema.info))
    details += description;
  description_.SetWindowTextW(u8tow(details).c_str());
  UpdateDescriptionLayout();

  std::wstring links;
  if (base || lite) {
    links =
        L"<a href=\"https://github.com/amzxyz/rime-wanxiang\">GitHub</a>"
        L"  ·  <a href=\"https://cnb.cool/amzxyz/rime-wanxiang\">" +
        LocalText(L"CNB 国内源", L"CNB 國內來源", L"CNB mirror") + L"</a>";
  }
  std::wstring author;
  if (const char* value = api_->get_schema_author(schema.info)) {
    author = u8tow(value);
    for (auto& character : author) {
      if (character == L'\r' || character == L'\n' || character == L'\t')
        character = L' ';
    }
    if (!author.empty())
      author = LocalText(L"作者：", L"作者：", L"By: ") + author;
  }
  ::SetDlgItemTextW(m_hWnd, IDC_SCHEMA_PROJECT_LINKS, links.c_str());
  ::SetDlgItemTextW(m_hWnd, IDC_SCHEMA_AUTHOR, author.c_str());
  RECT author_rect =
      links.empty() ? RECT{210, 233, 428, 245} : RECT{302, 233, 428, 245};
  ::MapDialogRect(m_hWnd, &author_rect);
  if (::GetDlgItem(m_hWnd, settings_navigation::kInput)) {
    const int navigation_offset = static_cast<int>(
        settings_navigation::MapDialogUnits(
            m_hWnd, 0, 0, settings_navigation::kSidebarWidthDlu, 0)
            .right);
    ::OffsetRect(&author_rect, navigation_offset, 0);
  }
  ::SetWindowPos(GetDlgItem(IDC_SCHEMA_AUTHOR), nullptr, author_rect.left,
                 author_rect.top, author_rect.right - author_rect.left,
                 author_rect.bottom - author_rect.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
  ::ShowWindow(GetDlgItem(IDC_SCHEMA_PROJECT_LINKS),
               links.empty() ? SW_HIDE : SW_SHOW);
  ::ShowWindow(GetDlgItem(IDC_SCHEMA_AUTHOR),
               author.empty() ? SW_HIDE : SW_SHOW);
  ::ShowWindow(GetDlgItem(IDC_SCHEMA_UPDATE_SETTINGS),
               lite ? SW_SHOW : SW_HIDE);
  if (lite) {
    if (!update_frequency_modified_)
      selected_update_frequency_ = LoadUpdateFrequency(schema.id);
    update_frequency_.SetCurSel(selected_update_frequency_);
  }
  ::ShowWindow(GetDlgItem(IDC_SCHEMA_RESTORE_PACKAGE), SW_HIDE);
  ::ShowWindow(GetDlgItem(IDC_INPUT_MODE), lite ? SW_SHOW : SW_HIDE);
  if (lite)
    AdjustInputModeWidth();
  if (!selected_schema_uses_model_)
    settings_navigation::SetMissingModelHint(m_hWnd, false);
  ShowModelControls(selected_schema_uses_model_);
  UpdateModelUi();
  CRect details_rect;
  ::GetWindowRect(GetDlgItem(IDC_SCHEMA_DETAIL_GROUP), &details_rect);
  ::MapWindowPoints(HWND_DESKTOP, m_hWnd,
                    reinterpret_cast<POINT*>(&details_rect), 2);
  RedrawWindow(&details_rect, nullptr,
               RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
}

void SwitcherSettingsDialog::AdjustInputModeWidth() {
  if (!input_mode_.IsWindow())
    return;
  const int selected = input_mode_.GetCurSel();
  if (selected == CB_ERR)
    return;
  CRect available;
  ::GetWindowRect(GetDlgItem(IDC_SCHEMA_DESCRIPTION), &available);
  ::MapWindowPoints(HWND_DESKTOP, m_hWnd, reinterpret_cast<POINT*>(&available),
                    2);
  HDC dc = ::GetDC(input_mode_);
  HFONT font =
      reinterpret_cast<HFONT>(::SendMessageW(input_mode_, WM_GETFONT, 0, 0));
  HGDIOBJ previous = font ? ::SelectObject(dc, font) : nullptr;
  const int length = input_mode_.GetLBTextLen(selected);
  std::wstring value(length + 1, L'\0');
  input_mode_.GetLBText(selected, value.data());
  SIZE extent = {};
  ::GetTextExtentPoint32W(dc, value.c_str(), length, &extent);
  if (previous)
    ::SelectObject(dc, previous);
  ::ReleaseDC(input_mode_, dc);
  const int desired =
      static_cast<int>(extent.cx) + ::GetSystemMetrics(SM_CXVSCROLL) + 24;
  const int base_width = static_cast<int>(input_mode_base_rect_.Width());
  CRect version_rect;
  ::GetWindowRect(GetDlgItem(IDC_SCHEMA_DETAIL_VERSION), &version_rect);
  ::MapWindowPoints(HWND_DESKTOP, m_hWnd,
                    reinterpret_cast<POINT*>(&version_rect), 2);
  RECT spacing = {0, 0, 4, 0};
  ::MapDialogRect(m_hWnd, &spacing);
  int left_limit = ::IsWindowVisible(GetDlgItem(IDC_SCHEMA_DETAIL_VERSION))
                       ? version_rect.right + spacing.right
                       : available.left;
  if (HWND defaults_button = GetDlgItem(IDC_SWITCH_DEFAULT_ENTRY)) {
    CRect button_rect;
    ::GetWindowRect(defaults_button, &button_rect);
    ::MapWindowPoints(HWND_DESKTOP, m_hWnd,
                      reinterpret_cast<POINT*>(&button_rect), 2);
    left_limit = (std::max)(
        left_limit, static_cast<int>(button_rect.right + spacing.right));
  }
  const int available_width =
      static_cast<int>(input_mode_base_rect_.right - left_limit);
  const int width =
      (std::min)((std::max)(base_width, desired), available_width);
  ::SetWindowPos(input_mode_, nullptr, input_mode_base_rect_.right - width,
                 input_mode_base_rect_.top, width,
                 input_mode_base_rect_.Height(), SWP_NOZORDER | SWP_NOACTIVATE);
  input_mode_.SetDroppedWidth((std::max)(width, desired));
}

bool SwitcherSettingsDialog::HasUnappliedChanges() const {
  return HasPendingChanges();
}

bool SwitcherSettingsDialog::ConfirmClose() {
  return ConfirmDiscardChanges();
}

void SwitcherSettingsDialog::PrepareClose() {
  DiscardPendingModel();
  KillTimer(kModelTimer);
}

void SwitcherSettingsDialog::UpdateDescriptionLayout() {
  if (!description_.IsWindow())
    return;
  ::ShowScrollBar(description_, SB_VERT, FALSE);
  CRect client;
  description_.GetClientRect(&client);
  RECT inset = {4, 4, 4, 4};
  ::MapDialogRect(m_hWnd, &inset);
  RECT format = {client.left + inset.left, client.top + inset.top,
                 client.right - inset.right, client.bottom - inset.bottom};
  ::SendMessageW(description_, EM_SETRECTNP, 0,
                 reinterpret_cast<LPARAM>(&format));

  HDC dc = ::GetDC(description_);
  HFONT font =
      reinterpret_cast<HFONT>(::SendMessageW(description_, WM_GETFONT, 0, 0));
  const HGDIOBJ previous = font ? ::SelectObject(dc, font) : nullptr;
  TEXTMETRICW metrics = {};
  ::GetTextMetricsW(dc, &metrics);
  if (previous)
    ::SelectObject(dc, previous);
  ::ReleaseDC(description_, dc);
  const int content_height = description_.GetLineCount() * metrics.tmHeight;
  const bool overflow = content_height > format.bottom - format.top;
  ::ShowScrollBar(description_, SB_VERT, overflow);
  description_.Invalidate();
}

void SwitcherSettingsDialog::ApplyRoundedRegion(HWND control, int radius_dlu) {
  if (!::IsWindow(control))
    return;
  RECT client = {};
  ::GetClientRect(control, &client);
  RECT radius = {0, 0, radius_dlu, radius_dlu};
  ::MapDialogRect(m_hWnd, &radius);
  const int diameter = (std::max)(4, static_cast<int>(radius.right));
  HRGN region = ::CreateRoundRectRgn(client.left, client.top, client.right + 1,
                                     client.bottom + 1, diameter, diameter);
  if (region && !::SetWindowRgn(control, region, TRUE))
    ::DeleteObject(region);
}

void SwitcherSettingsDialog::ApplyControlRounding() {
  for (const int id : {IDOK, IDC_CHECK_SCHEME_UPDATES, IDC_MODEL_DOWNLOAD,
                       IDC_MODEL_SECONDARY}) {
    settings_navigation::StyleActionButton(
        m_hWnd, static_cast<WORD>(id),
        id == IDC_CHECK_SCHEME_UPDATES
            ? settings_navigation::ToggleState::Background::ButtonFace
            : settings_navigation::ToggleState::Background::Window);
  }
  settings_navigation::StyleInput(m_hWnd, IDC_SCHEMA_DESCRIPTION);
  ApplyRoundedRegion(GetDlgItem(IDC_MODEL_PROGRESS), 3);
}

void SwitcherSettingsDialog::ShowModelControls(bool show) {
  constexpr int controls[] = {
      IDC_MODEL_GROUP,    IDC_MODEL_NAME,          IDC_MODEL_DESCRIPTION,
      IDC_MODEL_NOTE,     IDC_MODEL_DOWNLOAD,      IDC_MODEL_SECONDARY,
      IDC_MODEL_PROGRESS, IDC_MODEL_PROGRESS_TEXT, IDC_MODEL_DOWNLOAD_STATUS,
  };
  for (const int control : controls)
    ::ShowWindow(GetDlgItem(control), show ? SW_SHOW : SW_HIDE);
  ::ShowWindow(GetDlgItem(IDC_MODEL_SOURCE), SW_HIDE);
}

std::wstring SwitcherSettingsDialog::ModelErrorText(HRESULT error_code) const {
  std::wstring message;
  if (error_code == HRESULT_FROM_WIN32(ERROR_DISK_FULL))
    return LocalText(L"下载磁盘空间不足，请释放空间后重试。",
                     L"下載磁碟空間不足，請釋放空間後重試。",
                     L"Download disk is full. Free space and retry.");
  if (error_code == HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED))
    return LocalText(L"下载缓存没有写入权限，请检查文件夹权限。",
                     L"下載快取沒有寫入權限，請檢查資料夾權限。",
                     L"Cannot write to the cache. Check folder permissions.");
  if (error_code == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND) ||
      error_code == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))
    return LocalText(L"下载缓存路径不存在，需要修复或重新下载。",
                     L"下載快取路徑不存在，需要修復或重新下載。",
                     L"Download cache path is missing. Repair or restart.");
  constexpr unsigned int kHttpFacility = 25;
  if (HRESULT_FACILITY(error_code) == kHttpFacility) {
    switch (HRESULT_CODE(error_code)) {
      case 403:
        message = LocalText(L"下载源拒绝了访问。", L"下載來源拒絕了存取。",
                            L"The download source denied access.");
        break;
      case 404:
        message = LocalText(L"下载文件不存在。", L"下載檔案不存在。",
                            L"The download file was not found.");
        break;
      case 408:
        message = LocalText(L"连接下载源超时。", L"連線下載來源逾時。",
                            L"The download source timed out.");
        break;
      case 429:
        message = LocalText(L"下载源请求过多，请稍后继续。",
                            L"下載來源要求過多，請稍後繼續。",
                            L"The download source is busy. Try again later.");
        break;
      default:
        if (HRESULT_CODE(error_code) >= 500)
          message =
              LocalText(L"下载源暂时不可用。", L"下載來源暫時無法使用。",
                        L"The download source is temporarily unavailable.");
        break;
    }
  }
  if (message.empty()) {
    message = LocalText(
        L"下载暂时无法继续，请检查网络后重试。",
        L"下載暫時無法繼續，請檢查網路後重試。",
        L"The download cannot continue. Check the network and retry.");
  }
  return message;
}

bool SwitcherSettingsDialog::ModelUiNeedsRefresh(
    const WanxiangModelManager::Progress& progress) const {
  using State = WanxiangModelManager::State;
  if (!model_ui_snapshot_valid_ || progress.state != model_ui_state_ ||
      progress.total != model_ui_total_ ||
      progress.error_code != model_ui_error_code_ ||
      progress.error_context != model_ui_error_context_) {
    return true;
  }
  // Transfer counters are the only values that should repaint on the timer.
  // Stable installed/not-installed states must remain completely idle.
  return progress.state == State::Downloading &&
         progress.transferred != model_ui_transferred_;
}

void SwitcherSettingsDialog::UpdateModelUi(
    const WanxiangModelManager::Progress* snapshot) {
  if (!selected_schema_uses_model_) {
    ShowModelControls(false);
    return;
  }
  const auto progress = snapshot ? *snapshot : model_manager_.GetProgress();
  using State = WanxiangModelManager::State;
  const auto state = progress.state;
  settings_navigation::SetMissingModelHint(
      m_hWnd, selected_schema_ < schemas_.size() &&
                  schemas_[selected_schema_].initial_enabled &&
                  (state == State::NotInstalled || state == State::Paused));
  // Only update changed text; avoid flashing default and actual state messages.
  const auto set_text = [&](int id, const std::wstring& text) {
    HWND control = GetDlgItem(id);
    const int length = ::GetWindowTextLengthW(control);
    std::wstring previous(length + 1, L'\0');
    ::GetWindowTextW(control, previous.data(), length + 1);
    previous.resize(length);
    if (previous != text)
      ::SetWindowTextW(control, text.c_str());
  };
  const auto target_size = latest_model_size_
                               ? latest_model_size_
                               : WanxiangModelManager::kExpectedSize;
  const auto installed_size =
      state == State::Installed || state == State::Modified
          ? model_manager_.InstalledSize()
          : 0;
  wchar_t model_summary[192] = {};
  swprintf_s(model_summary,
             LocalText(L"提升长句和上下文预测 · %.1f MB · CNB / GitHub",
                       L"提升長句和上下文預測 · %.1f MB · CNB / GitHub",
                       L"Improves long phrases and context prediction · "
                       L"%.1f MB · CNB / GitHub")
                 .c_str(),
             (installed_size ? installed_size : target_size) / 1000000.0);
  set_text(IDC_MODEL_DESCRIPTION, model_summary);
  set_text(IDC_MODEL_SOURCE, L"");
  const auto control_is_visible = [](HWND control) {
    return (::GetWindowLongPtrW(control, GWL_STYLE) & WS_VISIBLE) != 0;
  };
  const auto show_if_changed = [](HWND control, bool visible) {
    if (((::GetWindowLongPtrW(control, GWL_STYLE) & WS_VISIBLE) != 0) !=
        visible) {
      ::ShowWindow(control, visible ? SW_SHOWNA : SW_HIDE);
    }
  };
  show_if_changed(GetDlgItem(IDC_MODEL_SOURCE), false);
  const bool active = state == State::Downloading ||
                      state == State::WaitingRetry || state == State::Paused ||
                      state == State::Transferred || state == State::Error;
  model_status_active_ = (active && state != State::Downloading) ||
                         state == State::RestartRequired ||
                         model_operation_failed_ ||
                         pending_model_action_ != PendingModelAction::None ||
                         (state == State::Modified && !model_update_available_);
  show_if_changed(GetDlgItem(IDC_MODEL_PROGRESS), active);
  show_if_changed(GetDlgItem(IDC_MODEL_PROGRESS_TEXT), active);
  if (active) {
    const auto total = progress.total ? progress.total : target_size;
    const int value = static_cast<int>(std::min<unsigned long long>(
        1000, progress.transferred * 1000 / total));
    if (model_progress_.GetPos() != value)
      model_progress_.SetPos(value);
    wchar_t label[16] = {};
    swprintf_s(label, L"%d%%", value / 10);
    if (model_progress_percent_ != label) {
      model_progress_percent_ = label;
      HWND percent = GetDlgItem(IDC_MODEL_PROGRESS_TEXT);
      ::SendMessageW(percent, WM_SETREDRAW, FALSE, 0);
      ::SetWindowTextW(percent, label);
      ::SendMessageW(percent, WM_SETREDRAW, TRUE, 0);
      ::InvalidateRect(percent, nullptr, FALSE);
    }
  } else {
    model_progress_percent_.clear();
  }
  std::wstring note, download_phase, download_speed, download_amount, primary,
      secondary;
  const auto format_download_amount = [&]() {
    const auto total = progress.total ? progress.total : target_size;
    wchar_t amount[64] = {};
    swprintf_s(amount, L"%.1f / %.1f MB", progress.transferred / 1000000.0,
               total / 1000000.0);
    return std::wstring(amount);
  };
  bool enabled = true;
  model_button_accent_ = false;
  if (state != State::Downloading) {
    last_progress_tick_ = 0;
    last_progress_bytes_ = progress.transferred;
  }
  switch (state) {
    case State::Downloading:
      note = LocalText(
          L"下载完成后自动校验并安装；点击“应用”完成重新部署。",
          L"下載完成後自動校驗並安裝；點擊「套用」完成重新部署。",
          L"The download is verified and installed automatically; select "
          L"Apply to redeploy.");
      download_phase = LocalText(L"正在下载", L"正在下載", L"Downloading");
      if (last_progress_tick_ && progress.transferred >= last_progress_bytes_) {
        const ULONGLONG now = ::GetTickCount64();
        const ULONGLONG elapsed = now - last_progress_tick_;
        if (elapsed) {
          wchar_t speed[48] = {};
          swprintf_s(speed, L"%.1f MB/s",
                     (progress.transferred - last_progress_bytes_) * 1000.0 /
                         elapsed / 1000000.0);
          download_speed = speed;
        }
      }
      last_progress_tick_ = ::GetTickCount64();
      last_progress_bytes_ = progress.transferred;
      download_amount = format_download_amount();
      primary = LocalText(L"暂停下载", L"暫停下載", L"Pause");
      break;
    case State::WaitingRetry:
      note = ModelErrorText(progress.error_code) +
             LocalText(L" 将自动重试。", L" 將自動重試。",
                       L" Retrying automatically.");
      download_phase = LocalText(L"等待重试", L"等待重試", L"Waiting to retry");
      download_amount = format_download_amount();
      primary = LocalText(L"立即重试", L"立即重試", L"Retry now");
      break;
    case State::Paused:
      note = LocalText(L"已暂停，可继续下载。", L"已暫停，可繼續下載。",
                       L"Paused. Resume when ready.");
      download_phase = LocalText(L"已暂停", L"已暫停", L"Paused");
      download_amount = format_download_amount();
      primary = LocalText(L"继续下载", L"繼續下載", L"Resume");
      break;
    case State::RestartRequired:
      note = LocalText(L"原下载缓存已丢失，需要重新下载。",
                       L"原下載快取已遺失，需要重新下載。",
                       L"The previous download cache is missing. Start again.");
      primary = LocalText(L"重新下载", L"重新下載", L"Restart");
      break;
    case State::Error:
      note = ModelErrorText(progress.error_code);
      if (progress.error_context == BG_ERROR_CONTEXT_LOCAL_FILE &&
          HRESULT_CODE(progress.error_code) != ERROR_DISK_FULL &&
          HRESULT_CODE(progress.error_code) != ERROR_ACCESS_DENIED) {
        note = LocalText(
            L"无法访问下载缓存，请检查目录和磁盘后重试。",
            L"無法存取下載快取，請檢查目錄和磁碟後重試。",
            L"Cannot access the download cache. Check the folder and disk.");
      }
      download_phase =
          LocalText(L"下载中断", L"下載中斷", L"Download interrupted");
      download_amount = format_download_amount();
      primary = LocalText(L"重试", L"重試", L"Retry");
      break;
    case State::Transferred:
      note = LocalText(L"下载完成，正在校验。", L"下載完成，正在校驗。",
                       L"Verifying the downloaded grammar model.");
      primary = LocalText(L"正在校验", L"正在校驗", L"Verifying");
      enabled = false;
      break;
    case State::Installed:
      secondary =
          LocalText(L"移除语法模型", L"移除語法模型", L"Remove grammar model");
      break;
    case State::Modified:
      note =
          model_update_available_
              ? L""
              : LocalText(L"现有语法模型不是此处管理的版本。",
                          L"現有語法模型不是此處管理的版本。",
                          L"The existing grammar model is not managed here.");
      secondary =
          LocalText(L"移除语法模型", L"移除語法模型", L"Remove grammar model");
      break;
    default:
      note = LocalText(
          L"下载完成后自动校验并安装；点击“应用”完成重新部署。",
          L"下載完成後自動校驗並安裝；點擊「套用」完成重新部署。",
          L"The download is verified and installed automatically; select "
          L"Apply to redeploy.");
      primary = LocalText(L"下载语法模型", L"下載語法模型",
                          L"Download grammar model");
      break;
  }
  if (model_update_available_ &&
      pending_model_action_ == PendingModelAction::None &&
      (state == State::Installed || state == State::Modified)) {
    primary =
        LocalText(L"更新语法模型", L"更新語法模型", L"Update grammar model");
    enabled = true;
    model_button_accent_ = true;
  }
  if (pending_model_action_ == PendingModelAction::Install) {
    note = combined_update_pending_
               ? LocalText(L"已安装 · 正在更新方案，完成后自动部署",
                           L"已安裝 · 正在更新方案，完成後自動部署",
                           L"Installed · Updating schema before deployment")
               : LocalText(L"已安装 · 待应用", L"已安裝 · 待套用",
                           L"Installed · Apply pending");
    primary.clear();
    secondary.clear();
  } else if (pending_model_action_ == PendingModelAction::Remove) {
    note = LocalText(L"已移除 · 待应用", L"已移除 · 待套用",
                     L"Removed · Apply pending");
    primary.clear();
    secondary = LocalText(L"取消移除", L"取消移除", L"Undo removal");
  }
  if ((active && state != State::Transferred) ||
      state == State::RestartRequired)
    secondary = LocalText(L"取消下载", L"取消下載", L"Cancel download");
  if (model_operation_failed_) {
    if (pending_model_action_ == PendingModelAction::Install) {
      note = LocalText(L"安装未完成，请点击“应用”重试。",
                       L"安裝未完成，請點擊「套用」重試。",
                       L"Installation did not finish. Select Apply to retry.");
      primary.clear();
    } else if (pending_model_action_ == PendingModelAction::Remove) {
      note = LocalText(L"移除未完成，请点击“应用”重试。",
                       L"移除未完成，請點擊「套用」重試。",
                       L"Removal did not finish. Select Apply to retry.");
    } else {
      note = LocalText(
          L"安装未完成。重试时会复用已校验的下载。",
          L"安裝未完成。重試時會重用已校驗的下載。",
          L"Installation did not finish. Verified downloads are reused.");
      primary = LocalText(L"重试安装", L"重試安裝", L"Retry install");
      enabled = true;
    }
  }
  if (combined_update_pending_ &&
      (state == State::Downloading || state == State::WaitingRetry ||
       state == State::Paused || state == State::Transferred)) {
    note = LocalText(L"语法模型安装后继续更新方案，最后统一重新部署。",
                     L"語法模型安裝後繼續更新方案，最後統一重新部署。",
                     L"The schema update follows model installation; "
                     L"deployment runs once at the end.");
  }
  if ((state == State::Installed || state == State::Modified) && note.empty()) {
    SYSTEMTIME installed = {};
    if (WanxiangModelManager::LoadLastInstalledTime(&installed)) {
      wchar_t date[64] = {};
      swprintf_s(
          date,
          LocalText(L"上次更新：%04u-%02u-%02u", L"上次更新：%04u-%02u-%02u",
                    L"Last updated: %04u-%02u-%02u")
              .c_str(),
          installed.wYear, installed.wMonth, installed.wDay);
      note = date;
    }
  }
  if (state == State::NotInstalled && update_check_) {
    primary = LocalText(L"正在检查…", L"正在檢查…", L"Checking…");
    enabled = false;
  }
  set_text(IDC_MODEL_NOTE, note);
  std::wstring download_status = download_phase;
  if (!download_speed.empty())
    download_status += L" · " + download_speed;
  if (!download_amount.empty())
    download_status += L" · " + download_amount;
  model_download_phase_ = std::move(download_phase);
  model_download_speed_ = std::move(download_speed);
  model_download_amount_ = std::move(download_amount);
  set_text(IDC_MODEL_DOWNLOAD_STATUS, download_status);
  show_if_changed(GetDlgItem(IDC_MODEL_DOWNLOAD_STATUS),
                  !download_status.empty());
  const CRect& primary_rect =
      active ? model_active_primary_rect_ : model_primary_rect_;
  const bool primary_visible = !primary.empty();
  const bool use_primary_slot = primary.empty() && (state == State::Installed ||
                                                    state == State::Modified);
  const CRect& secondary_rect = active ? model_active_secondary_rect_
                                : use_primary_slot ? model_primary_rect_
                                                   : model_secondary_rect_;
  const bool secondary_visible = !secondary.empty();
  const auto placement_changed = [&](HWND control, const CRect& target,
                                     bool visible) {
    CRect current;
    ::GetWindowRect(control, &current);
    ::MapWindowPoints(HWND_DESKTOP, m_hWnd, reinterpret_cast<POINT*>(&current),
                      2);
    return current != target || control_is_visible(control) != visible;
  };
  HWND primary_button = GetDlgItem(IDC_MODEL_DOWNLOAD);
  HWND secondary_button = GetDlgItem(IDC_MODEL_SECONDARY);
  const bool relayout =
      placement_changed(primary_button, primary_rect, primary_visible) ||
      placement_changed(secondary_button, secondary_rect, secondary_visible);
  if (relayout)
    ::SendMessageW(m_hWnd, WM_SETREDRAW, FALSE, 0);
  const auto place_control = [&](HWND control, WORD id, const CRect& target,
                                 const std::wstring& label, bool visible,
                                 bool control_enabled) {
    CRect current;
    ::GetWindowRect(control, &current);
    ::MapWindowPoints(HWND_DESKTOP, m_hWnd, reinterpret_cast<POINT*>(&current),
                      2);
    const bool moved = current != target;
    const bool visibility_changed = control_is_visible(control) != visible;
    if (moved || visibility_changed)
      ::ShowWindow(control, SW_HIDE);
    if (moved) {
      // Rounded child windows can copy their old edge pixels when moved.  Drop
      // those pixels and rebuild the region at the destination instead.
      ::SetWindowRgn(control, nullptr, FALSE);
      ::SetWindowPos(
          control, nullptr, target.left, target.top, target.Width(),
          target.Height(),
          SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS | SWP_NOREDRAW);
      settings_navigation::StyleActionButton(m_hWnd, id);
    }
    set_text(id, label);
    if ((::IsWindowEnabled(control) != FALSE) != control_enabled)
      ::EnableWindow(control, control_enabled);
    if (visible)
      ::ShowWindow(control, SW_SHOWNA);
    if (visible && (moved || visibility_changed)) {
      ::RedrawWindow(control, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_UPDATENOW);
    }
  };
  place_control(primary_button, IDC_MODEL_DOWNLOAD, primary_rect, primary,
                primary_visible, enabled);
  place_control(secondary_button, IDC_MODEL_SECONDARY, secondary_rect,
                secondary, secondary_visible, true);
  if (relayout) {
    ::SendMessageW(m_hWnd, WM_SETREDRAW, TRUE, 0);
    ::RedrawWindow(m_hWnd, nullptr, nullptr,
                   RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN |
                       RDW_UPDATENOW);
  }
  model_ui_snapshot_valid_ = true;
  model_ui_state_ = state;
  model_ui_transferred_ = progress.transferred;
  model_ui_total_ = progress.total;
  model_ui_error_code_ = progress.error_code;
  model_ui_error_context_ = progress.error_context;
}

LRESULT SwitcherSettingsDialog::OnMeasureItem(UINT,
                                              WPARAM,
                                              LPARAM parameter,
                                              BOOL& handled) {
  auto* measure = reinterpret_cast<MEASUREITEMSTRUCT*>(parameter);
  if (!measure || (measure->CtlID != IDC_INPUT_MODE &&
                   measure->CtlID != IDC_SCHEMA_UPDATE_SETTINGS)) {
    handled = FALSE;
    return 0;
  }
  RECT height = {0, 0, 0, settings_navigation::kComboItemHeightDlu};
  ::MapDialogRect(m_hWnd, &height);
  measure->itemHeight = (std::max)(16u, static_cast<UINT>(height.bottom));
  handled = TRUE;
  return TRUE;
}

LRESULT SwitcherSettingsDialog::OnDrawItem(UINT,
                                           WPARAM,
                                           LPARAM parameter,
                                           BOOL& handled) {
  const auto* draw = reinterpret_cast<const DRAWITEMSTRUCT*>(parameter);
  if (!draw) {
    handled = FALSE;
    return 0;
  }
  const int id = static_cast<int>(draw->CtlID);
  const bool combo = id == IDC_INPUT_MODE || id == IDC_SCHEMA_UPDATE_SETTINGS;
  if (combo) {
    const bool edit_portion = (draw->itemState & ODS_COMBOBOXEDIT) != 0;
    const bool selected =
        (draw->itemState & ODS_SELECTED) != 0 && !edit_portion;
    const bool disabled = (draw->itemState & ODS_DISABLED) != 0;
    const COLORREF surface = settings_theme::GetColor(COLOR_WINDOW);
    const COLORREF selected_fill = settings_navigation::Mix(
        settings_theme::GetColor(COLOR_HIGHLIGHT), surface, 25);
    ::FillRect(draw->hDC, &draw->rcItem,
               settings_theme::GetBrush(COLOR_WINDOW));

    RECT selection = draw->rcItem;
    const int scale = ::GetDeviceCaps(draw->hDC, LOGPIXELSX);
    if (selected) {
      const int horizontal_inset = (std::max)(3, ::MulDiv(3, scale, 96));
      const int vertical_inset = (std::max)(1, ::MulDiv(1, scale, 96));
      selection.left += horizontal_inset;
      selection.top += vertical_inset;
      selection.right -= horizontal_inset;
      selection.bottom -= vertical_inset;
      HBRUSH selection_brush = ::CreateSolidBrush(selected_fill);
      HPEN selection_pen = ::CreatePen(PS_NULL, 0, selected_fill);
      const HGDIOBJ old_brush = ::SelectObject(draw->hDC, selection_brush);
      const HGDIOBJ old_pen = ::SelectObject(draw->hDC, selection_pen);
      const int radius = (std::max)(6, ::MulDiv(8, scale, 96));
      ::RoundRect(draw->hDC, selection.left, selection.top, selection.right,
                  selection.bottom, radius, radius);
      ::SelectObject(draw->hDC, old_pen);
      ::SelectObject(draw->hDC, old_brush);
      ::DeleteObject(selection_pen);
      ::DeleteObject(selection_brush);

      const int marker_width = (std::max)(2, ::MulDiv(3, scale, 96));
      RECT marker{selection.left + horizontal_inset,
                  selection.top + (selection.bottom - selection.top) / 4,
                  selection.left + horizontal_inset + marker_width,
                  selection.bottom - (selection.bottom - selection.top) / 4};
      HBRUSH marker_brush =
          ::CreateSolidBrush(settings_theme::GetColor(COLOR_HIGHLIGHT));
      HRGN marker_region =
          ::CreateRoundRectRgn(marker.left, marker.top, marker.right,
                               marker.bottom, marker_width, marker_width);
      if (marker_region) {
        ::FillRgn(draw->hDC, marker_region, marker_brush);
        ::DeleteObject(marker_region);
      }
      ::DeleteObject(marker_brush);
    }

    std::wstring label;
    int item = static_cast<int>(draw->itemID);
    if (item == -1)
      item =
          static_cast<int>(::SendMessageW(draw->hwndItem, CB_GETCURSEL, 0, 0));
    if (item != CB_ERR) {
      const int length = static_cast<int>(
          ::SendMessageW(draw->hwndItem, CB_GETLBTEXTLEN, item, 0));
      if (length >= 0) {
        label.resize(static_cast<size_t>(length) + 1);
        ::SendMessageW(draw->hwndItem, CB_GETLBTEXT, item,
                       reinterpret_cast<LPARAM>(label.data()));
        label.resize(static_cast<size_t>(length));
      }
    }
    RECT text_rectangle = draw->rcItem;
    text_rectangle.left += selected ? (std::max)(13, ::MulDiv(13, scale, 96))
                                    : (std::max)(7, ::MulDiv(7, scale, 96));
    text_rectangle.right -= (std::max)(7, ::MulDiv(7, scale, 96));
    ::SetBkMode(draw->hDC, TRANSPARENT);
    ::SetTextColor(
        draw->hDC,
        settings_theme::GetColor(disabled ? COLOR_GRAYTEXT : COLOR_WINDOWTEXT));
    HFONT font = reinterpret_cast<HFONT>(
        ::SendMessageW(draw->hwndItem, WM_GETFONT, 0, 0));
    const HGDIOBJ old_font = font ? ::SelectObject(draw->hDC, font) : nullptr;
    ::DrawTextW(
        draw->hDC, label.c_str(), -1, &text_rectangle,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (old_font)
      ::SelectObject(draw->hDC, old_font);
    handled = TRUE;
    return TRUE;
  }
  if (id == IDC_MODEL_DOWNLOAD_STATUS) {
    const int width = draw->rcItem.right - draw->rcItem.left;
    const int height = draw->rcItem.bottom - draw->rcItem.top;
    RECT canvas = {0, 0, width, height};
    HDC buffer = ::CreateCompatibleDC(draw->hDC);
    HBITMAP bitmap =
        buffer ? ::CreateCompatibleBitmap(draw->hDC, width, height) : nullptr;
    HGDIOBJ old_bitmap =
        bitmap ? ::SelectObject(buffer, bitmap) : static_cast<HGDIOBJ>(nullptr);
    HDC paint = old_bitmap ? buffer : draw->hDC;
    RECT paint_area = old_bitmap ? canvas : draw->rcItem;
    ::FillRect(paint, &paint_area, settings_theme::GetBrush(COLOR_WINDOW));
    ::SetBkMode(paint, TRANSPARENT);
    ::SetTextColor(paint, settings_theme::GetColor(COLOR_GRAYTEXT));
    HFONT font = reinterpret_cast<HFONT>(
        ::SendMessageW(draw->hwndItem, WM_GETFONT, 0, 0));
    const HGDIOBJ old_font = font ? ::SelectObject(paint, font) : nullptr;
    const int origin = old_bitmap ? 0 : draw->rcItem.left;
    const int top = old_bitmap ? 0 : draw->rcItem.top;
    const int bottom = old_bitmap ? height : draw->rcItem.bottom;
    SIZE phase_extent = {};
    ::GetTextExtentPoint32W(paint, model_download_phase_.c_str(),
                            static_cast<int>(model_download_phase_.size()),
                            &phase_extent);
    const std::wstring speed_reserve = L"· 9999.9 MB/s";
    SIZE speed_extent = {};
    ::GetTextExtentPoint32W(paint, speed_reserve.c_str(),
                            static_cast<int>(speed_reserve.size()),
                            &speed_extent);
    const int gap = (std::max)(4, height / 2);
    const int speed_left = origin + phase_extent.cx + gap;
    const int amount_left = speed_left + speed_extent.cx + gap;
    RECT phase = {origin, top, speed_left, bottom};
    RECT speed = {speed_left, top, amount_left, bottom};
    RECT amount = {amount_left, top, origin + width, bottom};
    const UINT format =
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX;
    ::DrawTextW(paint, model_download_phase_.c_str(), -1, &phase, format);
    const std::wstring speed_text =
        model_download_speed_.empty() ? L"" : L"· " + model_download_speed_;
    const std::wstring amount_text =
        model_download_amount_.empty() ? L"" : L"· " + model_download_amount_;
    ::DrawTextW(paint, speed_text.c_str(), -1, &speed, format);
    ::DrawTextW(paint, amount_text.c_str(), -1, &amount, format);
    if (old_font)
      ::SelectObject(paint, old_font);
    if (old_bitmap) {
      ::BitBlt(draw->hDC, draw->rcItem.left, draw->rcItem.top, width, height,
               buffer, 0, 0, SRCCOPY);
      ::SelectObject(buffer, old_bitmap);
    }
    if (bitmap)
      ::DeleteObject(bitmap);
    if (buffer)
      ::DeleteDC(buffer);
    handled = TRUE;
    return TRUE;
  }
  if (id == IDC_MODEL_PROGRESS_TEXT) {
    const int width = draw->rcItem.right - draw->rcItem.left;
    const int height = draw->rcItem.bottom - draw->rcItem.top;
    HDC buffer = ::CreateCompatibleDC(draw->hDC);
    HBITMAP bitmap =
        buffer ? ::CreateCompatibleBitmap(draw->hDC, width, height) : nullptr;
    HGDIOBJ old_bitmap =
        bitmap ? ::SelectObject(buffer, bitmap) : static_cast<HGDIOBJ>(nullptr);
    HDC paint = old_bitmap ? buffer : draw->hDC;
    RECT area = old_bitmap ? RECT{0, 0, width, height} : draw->rcItem;
    ::FillRect(paint, &area, settings_theme::GetBrush(COLOR_WINDOW));
    ::SetBkMode(paint, TRANSPARENT);
    ::SetTextColor(paint, settings_theme::GetColor(COLOR_WINDOWTEXT));
    HFONT font = reinterpret_cast<HFONT>(
        ::SendMessageW(draw->hwndItem, WM_GETFONT, 0, 0));
    const HGDIOBJ old_font = font ? ::SelectObject(paint, font) : nullptr;
    ::DrawTextW(paint, model_progress_percent_.c_str(), -1, &area,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    if (old_font)
      ::SelectObject(paint, old_font);
    if (old_bitmap) {
      ::BitBlt(draw->hDC, draw->rcItem.left, draw->rcItem.top, width, height,
               buffer, 0, 0, SRCCOPY);
      ::SelectObject(buffer, old_bitmap);
    }
    if (bitmap)
      ::DeleteObject(bitmap);
    if (buffer)
      ::DeleteDC(buffer);
    handled = TRUE;
    return TRUE;
  }
  const bool panel =
      id == IDC_SCHEMA_LIST_PANEL || id == IDC_SCHEMA_DETAIL_GROUP;
  const bool divider = id == IDC_MODEL_GROUP ||
                       id == IDC_SCHEMA_SHORTCUT_DIVIDER ||
                       id == IDC_SCHEMA_FOOTER_DIVIDER;
  const bool key =
      id == IDC_HOTKEYS || id == IDC_HOTKEY_GRAVE || id == IDC_HOTKEY_F4;
  if (!panel && !divider && !key) {
    handled = FALSE;
    return 0;
  }

  const auto blend = [](COLORREF base, COLORREF accent, int accent_percent) {
    const int base_percent = 100 - accent_percent;
    return RGB(
        (GetRValue(base) * base_percent + GetRValue(accent) * accent_percent) /
            100,
        (GetGValue(base) * base_percent + GetGValue(accent) * accent_percent) /
            100,
        (GetBValue(base) * base_percent + GetBValue(accent) * accent_percent) /
            100);
  };
  const COLORREF window_color = settings_theme::GetColor(COLOR_WINDOW);
  const COLORREF border_color = blend(
      window_color, settings_theme::GetColor(COLOR_3DSHADOW), panel ? 36 : 48);
  RECT rectangle = draw->rcItem;
  ::FillRect(draw->hDC, &rectangle,
             settings_theme::GetBrush(panel ? COLOR_3DFACE : COLOR_WINDOW));
  if (divider) {
    const int y = (rectangle.top + rectangle.bottom) / 2;
    HPEN pen = ::CreatePen(PS_SOLID, 1, border_color);
    const HGDIOBJ old_pen = ::SelectObject(draw->hDC, pen);
    ::MoveToEx(draw->hDC, rectangle.left, y, nullptr);
    ::LineTo(draw->hDC, rectangle.right, y);
    ::SelectObject(draw->hDC, old_pen);
    ::DeleteObject(pen);
    handled = TRUE;
    return TRUE;
  }

  rectangle.right -= 1;
  rectangle.bottom -= 1;
  HPEN pen = ::CreatePen(PS_SOLID, 1, border_color);
  HBRUSH brush = ::CreateSolidBrush(
      settings_theme::GetColor(panel ? COLOR_WINDOW : COLOR_BTNFACE));
  const HGDIOBJ old_pen = ::SelectObject(draw->hDC, pen);
  const HGDIOBJ old_brush = ::SelectObject(draw->hDC, brush);
  RECT rounding = {0, 0, panel ? 8 : 5, 0};
  ::MapDialogRect(m_hWnd, &rounding);
  const int radius = rounding.right > 4 ? static_cast<int>(rounding.right) : 4;
  ::RoundRect(draw->hDC, rectangle.left, rectangle.top, rectangle.right,
              rectangle.bottom, radius, radius);
  ::SelectObject(draw->hDC, old_brush);
  ::SelectObject(draw->hDC, old_pen);
  ::DeleteObject(brush);
  ::DeleteObject(pen);

  if (key) {
    wchar_t label[32] = {};
    ::GetWindowTextW(draw->hwndItem, label, static_cast<int>(_countof(label)));
    ::SetBkMode(draw->hDC, TRANSPARENT);
    ::SetTextColor(draw->hDC, ::IsWindowEnabled(draw->hwndItem)
                                  ? settings_theme::GetColor(COLOR_WINDOWTEXT)
                                  : settings_theme::GetColor(COLOR_GRAYTEXT));
    HFONT font = reinterpret_cast<HFONT>(
        ::SendMessageW(draw->hwndItem, WM_GETFONT, 0, 0));
    const HGDIOBJ old_font = font ? ::SelectObject(draw->hDC, font) : nullptr;
    ::DrawTextW(draw->hDC, label, -1, &rectangle,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (old_font)
      ::SelectObject(draw->hDC, old_font);
  }
  handled = TRUE;
  return TRUE;
}

LRESULT SwitcherSettingsDialog::OnCtlColorStatic(UINT,
                                                 WPARAM device_context,
                                                 LPARAM control,
                                                 BOOL& handled) {
  const int id = ::GetDlgCtrlID(reinterpret_cast<HWND>(control));
  if (id == IDC_SCHEMA_DESCRIPTION && description_brush_.m_hBrush) {
    ::SetTextColor(reinterpret_cast<HDC>(device_context),
                   settings_theme::GetColor(COLOR_WINDOWTEXT));
    ::SetBkMode(reinterpret_cast<HDC>(device_context), TRANSPARENT);
    return reinterpret_cast<LRESULT>(settings_theme::GetBrush(COLOR_WINDOW));
  }
  const bool muted =
      id == IDC_SCHEMA_LAST_CHECK || id == IDC_SCHEMA_DETAIL_VERSION ||
      id == IDC_SCHEMA_AUTHOR || id == IDC_MODEL_DESCRIPTION ||
      id == IDC_MODEL_SOURCE || id == IDC_MODEL_DOWNLOAD_STATUS ||
      (id == IDC_MODEL_NOTE && !model_status_active_);
  const bool card = id == IDC_SCHEMA_DETAIL_NAME ||
                    id == IDC_SCHEMA_DETAIL_VERSION || id == IDC_MODEL_NAME ||
                    id == IDC_MODEL_DESCRIPTION || id == IDC_MODEL_SOURCE ||
                    id == IDC_MODEL_NOTE || id == IDC_MODEL_PROGRESS_TEXT ||
                    id == IDC_MODEL_DOWNLOAD_STATUS ||
                    id == IDC_SCHEMA_PROJECT_LINKS || id == IDC_SCHEMA_AUTHOR ||
                    id == IDC_SCHEMA_SHORTCUT_LABEL || id == IDC_HOTKEY_PLUS ||
                    id == IDC_HOTKEY_OR;
  if (muted || card) {
    if (muted) {
      ::SetTextColor(reinterpret_cast<HDC>(device_context),
                     settings_theme::GetColor(COLOR_GRAYTEXT));
    }
    ::SetBkMode(reinterpret_cast<HDC>(device_context), TRANSPARENT);
    return reinterpret_cast<LRESULT>(
        settings_theme::GetBrush(card ? COLOR_WINDOW : COLOR_3DFACE));
  }
  handled = FALSE;
  return 0;
}

LRESULT SwitcherSettingsDialog::OnCtlColorEdit(UINT message,
                                               WPARAM device_context,
                                               LPARAM control,
                                               BOOL& handled) {
  return OnCtlColorStatic(message, device_context, control, handled);
}

LRESULT SwitcherSettingsDialog::OnSchemaCustomDraw(int,
                                                   LPNMHDR notification,
                                                   BOOL&) {
  auto* draw = reinterpret_cast<NMLVCUSTOMDRAW*>(notification);
  if (draw->nmcd.dwDrawStage == CDDS_PREPAINT)
    return CDRF_NOTIFYITEMDRAW;
  if (draw->nmcd.dwDrawStage != CDDS_ITEMPREPAINT)
    return CDRF_DODEFAULT;
  const HWND list = draw->nmcd.hdr.hwndFrom;
  const int item = static_cast<int>(draw->nmcd.dwItemSpec);
  const bool selected =
      (ListView_GetItemState(list, item, LVIS_SELECTED) & LVIS_SELECTED) != 0;
  const bool enabled = ::IsWindowEnabled(list) != FALSE;
  const COLORREF surface = settings_theme::GetColor(COLOR_WINDOW);
  const COLORREF accent = settings_theme::GetColor(COLOR_HIGHLIGHT);
  const COLORREF fill =
      selected ? settings_navigation::Mix(accent, surface, 38) : surface;
  HBRUSH background = ::CreateSolidBrush(fill);
  RECT row{};
  ListView_GetItemRect(list, item, &row, LVIR_BOUNDS);
  ::FillRect(draw->nmcd.hdc, &row, background);
  ::DeleteObject(background);
  RECT label{};
  ListView_GetItemRect(list, item, &label, LVIR_LABEL);
  const int size = settings_navigation::ScaledLogicalPixels(list, 14);
  RECT box{row.left + 2, row.top + (row.bottom - row.top - size) / 2,
           row.left + 2 + size,
           row.top + (row.bottom - row.top - size) / 2 + size};
  const bool checked = ListView_GetCheckState(list, item) != FALSE;
  const COLORREF border =
      checked ? accent : settings_theme::GetColor(COLOR_GRAYTEXT);
  HBRUSH brush = ::CreateSolidBrush(checked ? accent : surface);
  HPEN pen = ::CreatePen(PS_SOLID, 1, border);
  auto old_brush = ::SelectObject(draw->nmcd.hdc, brush);
  auto old_pen = ::SelectObject(draw->nmcd.hdc, pen);
  ::RoundRect(draw->nmcd.hdc, box.left, box.top, box.right, box.bottom, 5, 5);
  ::SelectObject(draw->nmcd.hdc, old_pen);
  ::SelectObject(draw->nmcd.hdc, old_brush);
  ::DeleteObject(brush);
  ::DeleteObject(pen);
  if (checked) {
    pen = ::CreatePen(PS_SOLID, (std::max)(1, size / 10),
                      settings_theme::GetColor(COLOR_HIGHLIGHTTEXT));
    old_pen = ::SelectObject(draw->nmcd.hdc, pen);
    ::MoveToEx(draw->nmcd.hdc, box.left + size / 4, box.top + size / 2,
               nullptr);
    ::LineTo(draw->nmcd.hdc, box.left + size * 2 / 5, box.top + size * 3 / 4);
    ::LineTo(draw->nmcd.hdc, box.left + size * 4 / 5, box.top + size / 4);
    ::SelectObject(draw->nmcd.hdc, old_pen);
    ::DeleteObject(pen);
  }
  wchar_t text[256]{};
  ListView_GetItemText(list, item, 0, text, _countof(text));
  label.left = (std::max)(label.left, box.right + 4);
  ::SetBkMode(draw->nmcd.hdc, TRANSPARENT);
  ::SetTextColor(
      draw->nmcd.hdc,
      settings_theme::GetColor(enabled ? COLOR_WINDOWTEXT : COLOR_GRAYTEXT));
  ::DrawTextW(
      draw->nmcd.hdc, text, -1, &label,
      DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
  return CDRF_SKIPDEFAULT;
}

LRESULT SwitcherSettingsDialog::OnButtonCustomDraw(int control_id,
                                                   LPNMHDR notification,
                                                   BOOL& handled) {
  auto* draw = reinterpret_cast<LPNMCUSTOMDRAW>(notification);
  if (!draw || draw->dwDrawStage != CDDS_PREPAINT) {
    handled = FALSE;
    return CDRF_DODEFAULT;
  }
  const bool accent =
      (control_id == IDC_CHECK_SCHEME_UPDATES && check_button_accent_) ||
      (control_id == IDC_MODEL_DOWNLOAD && model_button_accent_);
  if (!accent) {
    handled = FALSE;
    return CDRF_DODEFAULT;
  }
  ::SetTextColor(draw->hdc, RGB(16, 124, 65));
  return CDRF_NEWFONT;
}
void SwitcherSettingsDialog::FinishModelDownload() {
  model_operation_failed_ = true;
  std::wstring error;
  std::string unrecognized_model;
  bool installed =
      model_manager_.CompleteAndInstall(&error, {}, &unrecognized_model);
  if (!installed && !unrecognized_model.empty()) {
    const auto title =
        LocalText(L"语法模型更新", L"語法模型更新", L"Grammar model update");
    const auto message = LocalText(
        L"无法识别当前语法模型的版本。您可以保留当前模型，或先将它备份到用户"
        L"文件夹中的 .weasel-packages，再安装已下载的模型。",
        L"無法識別目前語法模型的版本。您可以保留目前模型，或先將它備份到使用"
        L"者資料夾中的 .weasel-packages，再安裝已下載的模型。",
        L"The current grammar model version could not be identified. Keep it "
        L"or back it up to .weasel-packages in the user folder and install "
        L"the downloaded model.");
    const auto update =
        LocalText(L"备份后更新", L"備份後更新", L"Back up and update");
    const auto keep =
        LocalText(L"保留当前模型", L"保留目前模型", L"Keep current model");
    const TASKDIALOG_BUTTON buttons[] = {{IDYES, update.c_str()},
                                         {IDCANCEL, keep.c_str()}};
    TASKDIALOGCONFIG dialog = {};
    dialog.cbSize = sizeof(dialog);
    dialog.hwndParent = m_hWnd;
    dialog.dwFlags = static_cast<TASKDIALOG_FLAGS>(
        TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW);
    dialog.pszWindowTitle = title.c_str();
    dialog.pszMainIcon = TD_WARNING_ICON;
    dialog.pszContent = message.c_str();
    dialog.cButtons = _countof(buttons);
    dialog.pButtons = buttons;
    dialog.nDefaultButton = IDCANCEL;
    int answer = IDCANCEL;
    if (FAILED(::TaskDialogIndirect(&dialog, &answer, nullptr, nullptr))) {
      answer =
          ::MessageBoxW(m_hWnd, message.c_str(), title.c_str(),
                        MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) == IDOK
              ? IDYES
              : IDCANCEL;
    }
    error.clear();
    if (answer == IDYES)
      installed = model_manager_.CompleteAndInstall(&error, unrecognized_model);
  }
  if (!installed) {
    combined_update_pending_ = false;
    if (!error.empty()) {
      ::MessageBoxW(m_hWnd, error.c_str(),
                    LocalText(L"无法安装语法模型", L"無法安裝語法模型",
                              L"Unable to install the grammar model")
                        .c_str(),
                    MB_OK | MB_ICONERROR);
    }
    UpdateModelUi();
    UpdateApplyButton();
    UpdateCheckButton();
    return;
  }
  model_operation_failed_ = false;
  pending_model_action_ = PendingModelAction::Install;
  UpdateApplyButton();
  UpdateModelUi();
  if (combined_update_pending_)
    StartSchemeUpdate(latest_scheme_release_, true);
}

LRESULT SwitcherSettingsDialog::OnInitDialog(UINT, WPARAM, LPARAM, BOOL&) {
  LayoutInputPage(m_hWnd);
  HWND last_check = GetDlgItem(IDC_SCHEMA_LAST_CHECK);
  LONG_PTR last_check_style = ::GetWindowLongPtrW(last_check, GWL_STYLE);
  last_check_style &= ~static_cast<LONG_PTR>(SS_TYPEMASK);
  last_check_style |= SS_RIGHT;
  ::SetWindowLongPtrW(last_check, GWL_STYLE, last_check_style);
  LOGFONTW base_font = {};
  ::GetObjectW(GetFont(), sizeof(base_font), &base_font);
  LOGFONTW heading = base_font;
  heading.lfWeight = FW_SEMIBOLD;
  if (heading_font_.CreateFontIndirect(&heading)) {
    for (int id : {IDC_SCHEMA_LIST_LABEL, IDC_SCHEMA_DETAIL_LABEL,
                   IDC_SCHEMA_DETAIL_NAME, IDC_MODEL_NAME}) {
      CWindow(GetDlgItem(id)).SetFont(heading_font_);
    }
  }

  schema_list_.SubclassWindow(GetDlgItem(IDC_SCHEMA_LIST));
  schema_list_.ModifyStyle(0, LVS_SHOWSELALWAYS);
  schema_list_.SetExtendedListViewStyle(
      LVS_EX_FULLROWSELECT | LVS_EX_CHECKBOXES | LVS_EX_DOUBLEBUFFER,
      LVS_EX_FULLROWSELECT | LVS_EX_CHECKBOXES | LVS_EX_DOUBLEBUFFER);
  schema_list_.SetBkColor(settings_theme::GetColor(COLOR_WINDOW));
  schema_list_.SetTextBkColor(settings_theme::GetColor(COLOR_WINDOW));

  CString schema_name;
  schema_name.LoadStringW(IDS_STR_SCHEMA_NAME);
  schema_list_.AddColumn(schema_name, 0);
  CRect rect;
  schema_list_.GetClientRect(&rect);
  // Put the native report-column boundary under the list's right frame.  The
  // boundary otherwise continues through the empty area below the final row.
  schema_list_.SetColumnWidth(0, rect.Width() + ::GetSystemMetrics(SM_CXEDGE));
  ::ShowScrollBar(schema_list_, SB_HORZ, FALSE);

  description_.Attach(GetDlgItem(IDC_SCHEMA_DESCRIPTION));
  const auto blend = [](COLORREF base, COLORREF accent, int accent_percent) {
    const int base_percent = 100 - accent_percent;
    return RGB(
        (GetRValue(base) * base_percent + GetRValue(accent) * accent_percent) /
            100,
        (GetGValue(base) * base_percent + GetGValue(accent) * accent_percent) /
            100,
        (GetBValue(base) * base_percent + GetBValue(accent) * accent_percent) /
            100);
  };
  description_brush_.CreateSolidBrush(
      blend(settings_theme::GetColor(COLOR_WINDOW),
            settings_theme::GetColor(COLOR_3DFACE), 35));
  model_progress_.Attach(GetDlgItem(IDC_MODEL_PROGRESS));
  model_progress_.SetRange32(0, 1000);
  input_mode_.Attach(GetDlgItem(IDC_INPUT_MODE));
  update_frequency_.Attach(GetDlgItem(IDC_SCHEMA_UPDATE_SETTINGS));
  settings_navigation::StyleCombo(m_hWnd, IDC_INPUT_MODE);
  settings_navigation::StyleCombo(m_hWnd, IDC_SCHEMA_UPDATE_SETTINGS);
  loading_input_mode_ = true;
  if (!LoadInputMode(&selected_input_mode_))
    selected_input_mode_ = L"全拼";
  int selected_mode = 0;
  for (int index = 0; index < static_cast<int>(_countof(kInputModes));
       ++index) {
    const auto& mode = kInputModes[index];
    const int row = input_mode_.AddString(
        LocalText(mode.simplified, mode.traditional, mode.english).c_str());
    input_mode_.SetItemData(row, static_cast<DWORD_PTR>(index));
    if (selected_input_mode_ == mode.value)
      selected_mode = row;
  }
  input_mode_.SetCurSel(selected_mode);
  selected_input_mode_ =
      kInputModes[static_cast<size_t>(input_mode_.GetItemData(selected_mode))]
          .value;
  initial_input_mode_ = selected_input_mode_;
  loading_input_mode_ = false;
  for (int frequency = kUpdateSmart; frequency <= kUpdateDisabled;
       ++frequency) {
    update_frequency_.AddString(UpdateFrequencyText(frequency).c_str());
  }
  selected_update_frequency_ = LoadUpdateFrequency("wanxiang_lite");
  initial_update_frequency_ = selected_update_frequency_;

  auto capture_control_rect = [&](int id, CRect* target) {
    ::GetWindowRect(GetDlgItem(id), target);
    ::MapWindowPoints(HWND_DESKTOP, m_hWnd, reinterpret_cast<POINT*>(target),
                      2);
  };
  capture_control_rect(IDC_MODEL_SECONDARY, &model_secondary_rect_);
  capture_control_rect(IDC_MODEL_DOWNLOAD, &model_primary_rect_);
  capture_control_rect(IDC_INPUT_MODE, &input_mode_base_rect_);
  RECT active_secondary = {384, 196, 444, 214};
  RECT active_primary = {452, 196, 512, 214};
  ::MapDialogRect(m_hWnd, &active_secondary);
  ::MapDialogRect(m_hWnd, &active_primary);
  model_active_secondary_rect_ = active_secondary;
  model_active_primary_rect_ = active_primary;

  ::ShowWindow(GetDlgItem(IDC_SCHEMA_UPDATE_SETTINGS), SW_HIDE);
  // Package importing remains hidden until conflict-safe transactional install
  // is implemented. Do not fall back to the legacy command window.
  ::ShowWindow(GetDlgItem(IDC_ADD_SCHEMA_GROUP), SW_HIDE);
  ::ShowWindow(GetDlgItem(IDC_GET_SCHEMATA), SW_HIDE);
  ::ShowWindow(GetDlgItem(IDC_ADD_SCHEME_URL), SW_HIDE);
  ::ShowWindow(GetDlgItem(IDC_IMPORT_SCHEME), SW_HIDE);
  WanxiangUpdateManager::Result cached;
  if (WanxiangUpdateManager::LoadCachedResult(&cached)) {
    scheme_update_available_ = cached.scheme_update_available;
    model_update_available_ = cached.model_update_available;
    latest_release_tag_ = cached.latest_tag;
    latest_model_sha256_ = cached.latest_model_sha256;
    latest_model_size_ = cached.latest_model_size;
    if (!latest_model_sha256_.empty() && latest_model_size_)
      model_manager_.ConfigureTarget(latest_model_sha256_, latest_model_size_);
    WanxiangUpdateManager::StoreAvailableCount(static_cast<unsigned int>(
        scheme_update_available_ + model_update_available_));
  }

  RECT switch_button_rect{356, 32,
                          356 + settings_navigation::kSecondaryButtonWidthDlu,
                          32 + settings_navigation::kButtonHeightDlu};
  ::MapDialogRect(m_hWnd, &switch_button_rect);
  HWND defaults_button = settings_navigation::Create(
      m_hWnd, L"BUTTON",
      LocalText(L"功能开关设置", L"功能開關設定", L"Function switches"),
      WS_TABSTOP | BS_PUSHBUTTON | WS_DISABLED, IDC_SWITCH_DEFAULT_ENTRY,
      switch_button_rect.left, switch_button_rect.top,
      switch_button_rect.right - switch_button_rect.left,
      switch_button_rect.bottom - switch_button_rect.top);
  if (defaults_button)
    settings_navigation::StyleActionButton(
        m_hWnd, IDC_SWITCH_DEFAULT_ENTRY,
        settings_navigation::ToggleState::Background::Window);

  Populate();
  ApplyControlRounding();
  ::EnableWindow(GetDlgItem(IDOK), FALSE);
  const auto user_folder = WeaselUserDataPath().wstring();
  ::SetDlgItemTextW(
      m_hWnd, IDC_USER_DATA_FOLDER,
      (L"<a id=\"open\">" + EscapeLinkText(user_folder) + L"</a>").c_str());
  if (const char* hotkeys = api_->get_hotkeys(settings_)) {
    const auto configured = u8tow(hotkeys);
    const bool grave = configured.find(L"Control+grave") != std::wstring::npos;
    const bool f4 = configured.find(L"F4") != std::wstring::npos;
    ::ShowWindow(GetDlgItem(IDC_HOTKEYS), grave ? SW_SHOW : SW_HIDE);
    ::ShowWindow(GetDlgItem(IDC_HOTKEY_PLUS), grave ? SW_SHOW : SW_HIDE);
    ::ShowWindow(GetDlgItem(IDC_HOTKEY_GRAVE), grave ? SW_SHOW : SW_HIDE);
    ::ShowWindow(GetDlgItem(IDC_HOTKEY_OR), grave && f4 ? SW_SHOW : SW_HIDE);
    ::ShowWindow(GetDlgItem(IDC_HOTKEY_F4), f4 ? SW_SHOW : SW_HIDE);
  }
  tooltip_.Create(m_hWnd);
  TOOLINFOW tool = {sizeof(tool)};
  tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
  tool.hwnd = m_hWnd;
  HWND grave_key = GetDlgItem(IDC_HOTKEY_GRAVE);
  tool.uId = reinterpret_cast<UINT_PTR>(grave_key);
  tooltip_text_ = LocalText(L"反引号键位于 Esc 下方、数字 1 左侧。",
                            L"反引號鍵位於 Esc 下方、數字 1 左側。",
                            L"The grave key is below Esc and left of 1.");
  tool.lpszText = const_cast<wchar_t*>(tooltip_text_.c_str());
  tooltip_.AddTool(&tool);
  UpdateLastCheckText();
  UpdateCheckButton();
  SetTimer(kModelTimer, 500);

  settings_navigation::Install(
      m_hWnd, settings_navigation::Page::Input,
      {IDOK,
       IDCANCEL,
       WeaselDisplayUserDataPath().wstring(),
       {IDC_SWITCHER_TITLE, IDC_USER_DATA_LABEL, IDC_USER_DATA_FOLDER}});
  const int navigation_offset = static_cast<int>(
      settings_navigation::MapDialogUnits(
          m_hWnd, 0, 0, settings_navigation::kSidebarWidthDlu, 0)
          .right);
  model_secondary_rect_.OffsetRect(navigation_offset, 0);
  model_primary_rect_.OffsetRect(navigation_offset, 0);
  model_active_secondary_rect_.OffsetRect(navigation_offset, 0);
  model_active_primary_rect_.OffsetRect(navigation_offset, 0);
  input_mode_base_rect_.OffsetRect(navigation_offset, 0);
  UpdateModelUi();
  UpdateApplyButton();
  CenterWindow();
  return settings_navigation::HostedPageInitResult();
}

LRESULT SwitcherSettingsDialog::OnClose(UINT, WPARAM, LPARAM, BOOL&) {
  if (combined_update_pending_ && !scheme_update_operation_) {
    model_manager_.Cancel();
    combined_update_pending_ = false;
    PrepareClose();
    EndDialog(IDCANCEL);
    return 0;
  }
  if (IsApplying()) {
    close_after_apply_ = true;
    ShowWindow(SW_HIDE);
    return 0;
  }
  if (settings_navigation::RequestClose(m_hWnd, IDCANCEL))
    return 0;
  if (!ConfirmClose())
    return 0;
  PrepareClose();
  EndDialog(IDCANCEL);
  return 0;
}

LRESULT SwitcherSettingsDialog::OnCloseCommand(WORD, WORD, HWND, BOOL&) {
  if (combined_update_pending_ && !scheme_update_operation_) {
    model_manager_.Cancel();
    combined_update_pending_ = false;
    PrepareClose();
    EndDialog(IDCANCEL);
    return 0;
  }
  if (IsApplying()) {
    close_after_apply_ = true;
    ShowWindow(SW_HIDE);
    return 0;
  }
  if (settings_navigation::RequestClose(m_hWnd, IDCANCEL))
    return 0;
  if (!ConfirmClose())
    return 0;
  PrepareClose();
  EndDialog(IDCANCEL);
  return 0;
}

LRESULT SwitcherSettingsDialog::OnNavigate(WORD, WORD id, HWND, BOOL&) {
  const auto page = settings_navigation::PageFromCommand(id);
  if (page == settings_navigation::Page::Input || IsApplying())
    return 0;
  if (settings_navigation::RequestNavigate(m_hWnd, id))
    return 0;
  if (!ConfirmDiscardChanges())
    return 0;
  PrepareClose();
  EndDialog(id);
  return 0;
}

LRESULT SwitcherSettingsDialog::OnTimer(UINT, WPARAM timer, LPARAM, BOOL&) {
  if (timer != kModelTimer)
    return 0;
  FinishApply();
  if (apply_operation_)
    return 0;
  if (scheme_update_operation_ && !scheme_update_operation_->done.load())
    UpdateCheckButton();
  FinishSchemeUpdate();
  FinishUpdateCheck();
  const auto progress = model_manager_.GetProgress();
  if (model_manager_.TryGithubFallback(progress)) {
    UpdateModelUi();
    return 0;
  }
  if (!model_operation_failed_ &&
      pending_model_action_ == PendingModelAction::None &&
      progress.state == WanxiangModelManager::State::Transferred) {
    UpdateModelUi();
    KillTimer(kModelTimer);
    FinishModelDownload();
    SetTimer(kModelTimer, 500);
  } else if (selected_schema_uses_model_ && ModelUiNeedsRefresh(progress)) {
    UpdateModelUi(&progress);
  }
  if (close_after_apply_ && !IsApplying()) {
    PrepareClose();
    EndDialog(IDCANCEL);
  }
  return 0;
}

LRESULT SwitcherSettingsDialog::OnCheckUpdates(WORD, WORD, HWND, BOOL&) {
  if (update_check_ || scheme_update_operation_ || combined_update_pending_)
    return 0;
  open_update_list_after_check_ = true;
  HWND button = GetDlgItem(IDC_CHECK_SCHEME_UPDATES);
  ::EnableWindow(button, FALSE);
  ::SetWindowTextW(button,
                   LocalText(L"正在检查…", L"正在檢查…", L"Checking…").c_str());
  check_button_accent_ = false;
  RedrawWindow(nullptr, nullptr,
               RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);

  update_check_ = std::make_shared<UpdateCheck>();
  const bool base_only = WanxiangUpdateManager::IsBaseOnlyInstallation();
  const std::string managed_id = base_only ? "wanxiang" : "wanxiang_lite";
  auto* rime_api = rime_get_api();
  for (const auto& schema : schemas_) {
    if (!schema.initial_enabled)
      continue;
    UpdateCheck::Scheme item;
    item.id = schema.id;
    item.name = schema.name;
    item.managed =
        item.id == managed_id || item.id == "wanxiang_abbrev" ||
        item.id == "wanxiang_english" || item.id == "wanxiang_mixedcode" ||
        item.id == "wanxiang_phrase" || item.id == "wanxiang_reverse" ||
        item.id == "wanxiang_t9" || item.id == "wanxiang_t9i";
    item.alternate_wanxiang =
        !item.managed && (item.id == "wanxiang" || item.id == "wanxiang_lite");
    if (item.alternate_wanxiang)
      item.installed_version =
          item.id == "wanxiang"
              ? WanxiangUpdateManager::LoadBaseSchemeVersion()
              : WanxiangUpdateManager::LoadInstalledSchemeVersion();
    RimeConfig config{};
    if (rime_api->schema_open(item.id.c_str(), &config)) {
      if (!item.managed && !item.alternate_wanxiang) {
        item.installed_version = u8tow(
            weasel::SwitchConfigString(rime_api, &config, "schema/version"));
        item.source = u8tow(
            weasel::SwitchConfigString(rime_api, &config, "schema/update_url"));
      }
      update_check_->check_model =
          update_check_->check_model ||
          weasel::SwitchConfigString(rime_api, &config, "grammar/language") ==
              WanxiangModelManager::kGrammarLanguage;
      rime_api->config_close(&config);
    } else if (item.id == "wanxiang" || item.id == "wanxiang_lite") {
      update_check_->check_model = true;
    }
    if (item.source.empty() && !item.managed && !item.alternate_wanxiang)
      item.source = BuiltInUpdateSource(item.id);
    update_check_->check_wanxiang =
        update_check_->check_wanxiang || item.managed;
    update_check_->schemes.push_back(std::move(item));
  }
  std::thread([check = update_check_]() {
    try {
      auto package_check = std::async(std::launch::async, [check] {
        return WanxiangUpdateManager::CheckNow(check->check_wanxiang,
                                               check->check_model);
      });
      std::vector<std::future<void>> pending;
      for (auto& item : check->schemes) {
        if (item.source.empty() && !item.alternate_wanxiang)
          continue;
        pending.emplace_back(std::async(std::launch::async, [&item] {
          if (item.alternate_wanxiang) {
            const auto edition =
                item.id == "wanxiang"
                    ? WanxiangUpdateManager::SchemeEdition::Base
                    : WanxiangUpdateManager::SchemeEdition::Lite;
            WanxiangUpdateManager::SchemeRelease release;
            std::wstring error;
            if (WanxiangUpdateManager::QueryLatestScheme(&release, &error,
                                                         edition))
              item.latest_tag = std::move(release.tag);
          } else {
            WanxiangUpdateManager::ReadSchemaSource(item.source,
                                                    &item.upstream_yaml);
          }
        }));
        if (pending.size() == 4) {
          for (auto& job : pending)
            job.get();
          pending.clear();
        }
      }
      for (auto& job : pending)
        job.get();
      check->result = package_check.get();
    } catch (...) {
      check->result.success = false;
    }
    check->done.store(true);
  }).detach();
  return 0;
}

void SwitcherSettingsDialog::FinishUpdateCheck() {
  if (!update_check_ || !update_check_->done.load())
    return;
  const auto check = std::move(update_check_);
  const auto& result = check->result;
  if (check->for_initial_model) {
    const auto& target = check->model;
    std::wstring error = result.error;
    if (model_manager_.GetProgress().state ==
        WanxiangModelManager::State::NotInstalled) {
      if (result.success &&
          model_manager_.ConfigureTarget(target.sha256, target.size)) {
        WanxiangUpdateManager::SaveLastModel(target);
        latest_model_sha256_ = target.sha256;
        latest_model_size_ = target.size;
        model_manager_.Start(&error, target.from_github);
      }
      if (!error.empty())
        ::MessageBoxW(m_hWnd, error.c_str(),
                      LocalText(L"无法开始下载", L"無法開始下載",
                                L"Unable to start download")
                          .c_str(),
                      MB_OK | MB_ICONERROR);
    }
    UpdateModelUi();
    UpdateCheckButton();
    return;
  }
  scheme_update_available_ = result.scheme_update_available;
  model_update_available_ = result.model_update_available;
  latest_release_tag_ = result.latest_tag;
  latest_scheme_release_.tag = result.latest_tag;
  latest_scheme_release_.url = result.latest_scheme_url;
  latest_scheme_release_.sha256 = result.latest_scheme_sha256;
  latest_scheme_release_.size = result.latest_scheme_size;
  latest_scheme_release_.from_cnb = result.latest_scheme_from_cnb;
  latest_scheme_release_.edition = result.edition;
  latest_model_sha256_ = result.latest_model_sha256;
  latest_model_size_ = result.latest_model_size;
  if (!latest_model_sha256_.empty() && latest_model_size_)
    model_manager_.ConfigureTarget(latest_model_sha256_, latest_model_size_);
  if (!result.error.empty())
    LOG(WARNING) << "Unable to check a Wanxiang update source: "
                 << wtou8(result.error);
  UpdateModelUi();
  UpdateCheckButton();
  UpdateLastCheckText();

  if (!open_update_list_after_check_)
    return;
  open_update_list_after_check_ = false;
  std::wstring report;
  auto* rime_api = rime_get_api();
  for (const auto& item : check->schemes) {
    const auto local =
        item.managed ? result.installed_scheme_version : item.installed_version;
    auto remote = item.managed ? result.latest_tag : item.latest_tag;
    if (!item.upstream_yaml.empty()) {
      RimeConfig config{};
      if (rime_api->config_load_string(&config, item.upstream_yaml.c_str())) {
        if (weasel::SwitchConfigString(rime_api, &config, "schema/schema_id") ==
            item.id) {
          remote = u8tow(
              weasel::SwitchConfigString(rime_api, &config, "schema/version"));
        }
        rime_api->config_close(&config);
      }
    }
    report += item.name + L" · ";
    if (!local.empty())
      report += local + L" · ";
    if (item.source.empty() && !item.managed && !item.alternate_wanxiang) {
      report +=
          LocalText(L"未配置更新源", L"未設定更新來源", L"No update source");
    } else if (remote.empty()) {
      report += LocalText(L"未获取到上游版本", L"未取得上游版本",
                          L"Upstream version unavailable");
    } else {
      const auto current = ComparableSchemeVersion(local);
      const auto upstream = ComparableSchemeVersion(remote);
      if (WanxiangUpdateManager::IsNewerVersion(upstream, current)) {
        report +=
            LocalText(L"有新版本 ", L"有新版本 ", L"New version ") + remote;
        if (!item.managed)
          report += LocalText(L"（由上游安装）", L"（由上游安裝）",
                              L" (install from upstream)");
      } else if (upstream == current || upstream == L"v" + current) {
        report += LocalText(L"版本相同", L"版本相同", L"Same version");
      } else {
        report += LocalText(L"上游版本 ", L"上游版本 ", L"Upstream version ") +
                  remote;
      }
    }
    report += L"\r\n";
  }
  if (report.empty())
    report =
        LocalText(L"没有已启用的输入方案。\r\n", L"沒有已啟用的輸入方案。\r\n",
                  L"No enabled input schemes.\r\n");
  if (check->check_model) {
    report +=
        LocalText(L"万象简体 LTS 语法模型 · ", L"萬象簡體 LTS 語法模型 · ",
                  L"Wanxiang Simplified LTS model · ");
    if (result.latest_model_sha256.empty())
      report += LocalText(L"未获取到更新信息", L"未取得更新資訊",
                          L"Update information unavailable");
    else if (result.model_update_available)
      report += LocalText(L"有更新", L"有更新", L"Update available");
    else if (model_manager_.InstalledSize())
      report +=
          LocalText(L"与更新源一致", L"與更新來源一致", L"Matches upstream");
    else
      report += LocalText(L"尚未安装", L"尚未安裝", L"Not installed");
  }
  ShowUpdateList(report);
}

void SwitcherSettingsDialog::UpdateCheckButton() {
  HWND button = GetDlgItem(IDC_CHECK_SCHEME_UPDATES);
  if (scheme_update_operation_ && !scheme_update_operation_->done.load()) {
    const auto phase = scheme_update_operation_->phase.load();
    const auto completed = scheme_update_operation_->completed.load();
    const auto total = scheme_update_operation_->total.load();
    std::wstring button_text;
    std::wstring status_text;
    switch (phase) {
      case SchemeUpdateOperation::Phase::Downloading: {
        const unsigned long long percent = total ? completed * 100 / total : 0;
        button_text = LocalText(L"下载 · ", L"下載 · ", L"Download · ") +
                      std::to_wstring(percent) + L"%";
        wchar_t progress[128] = {};
        swprintf_s(progress,
                   LocalText(L"正在下载方案：%.1f / %.1f MB",
                             L"正在下載方案：%.1f / %.1f MB",
                             L"Downloading schema: %.1f / %.1f MB")
                       .c_str(),
                   completed / 1048576.0, total / 1048576.0);
        status_text = progress;
        break;
      }
      case SchemeUpdateOperation::Phase::Verifying:
        button_text = LocalText(L"正在校验…", L"正在校驗…", L"Verifying…");
        status_text = LocalText(L"正在校验下载文件…", L"正在校驗下載檔案…",
                                L"Verifying downloaded files…");
        break;
      case SchemeUpdateOperation::Phase::Extracting:
        button_text = LocalText(L"正在解压…", L"正在解壓…", L"Extracting…");
        status_text = LocalText(L"正在解压输入方案…", L"正在解壓輸入方案…",
                                L"Extracting schema…");
        break;
      case SchemeUpdateOperation::Phase::Installing:
        button_text = LocalText(L"正在安装…", L"正在安裝…", L"Installing…");
        status_text = LocalText(L"正在安装方案文件…", L"正在安裝方案檔案…",
                                L"Installing schema files…");
        break;
      case SchemeUpdateOperation::Phase::Deploying:
        button_text = LocalText(L"正在部署…", L"正在部署…", L"Deploying…");
        status_text =
            LocalText(L"正在重新部署输入方案…", L"正在重新部署輸入方案…",
                      L"Redeploying schema…");
        break;
      case SchemeUpdateOperation::Phase::RollingBack:
        button_text = LocalText(L"正在恢复…", L"正在還原…", L"Restoring…");
        status_text = LocalText(L"正在恢复更新前的方案文件…",
                                L"正在還原更新前的方案檔案…",
                                L"Restoring previous schema files…");
        break;
      case SchemeUpdateOperation::Phase::Finalizing:
        button_text = LocalText(L"正在完成…", L"正在完成…", L"Finishing…");
        status_text =
            LocalText(L"正在完成输入方案更新…", L"正在完成輸入方案更新…",
                      L"Finishing schema update…");
        break;
      case SchemeUpdateOperation::Phase::Preparing:
      default:
        button_text = LocalText(L"正在准备…", L"正在準備…", L"Preparing…");
        status_text =
            LocalText(L"正在准备输入方案更新…", L"正在準備輸入方案更新…",
                      L"Preparing schema update…");
        break;
    }
    check_button_accent_ = false;
    ::SetWindowTextW(button, button_text.c_str());
    ::EnableWindow(button, FALSE);
    HWND status = GetDlgItem(IDC_SCHEMA_LAST_CHECK);
    ::SetWindowTextW(status, status_text.c_str());
    ::ShowWindow(status, SW_SHOW);
    return;
  }
  if (combined_update_pending_) {
    check_button_accent_ = false;
    ::SetWindowTextW(button, LocalText(L"正在更新 · 1/2", L"正在更新 · 1/2",
                                       L"Updating · 1/2")
                                 .c_str());
    ::EnableWindow(button, FALSE);
    return;
  }
  if (update_check_ && !update_check_->done.load()) {
    check_button_accent_ = false;
    ::SetWindowTextW(
        button, LocalText(L"正在检查…", L"正在檢查…", L"Checking…").c_str());
    ::EnableWindow(button, FALSE);
    return;
  }
  const int count = static_cast<int>(scheme_update_available_) +
                    static_cast<int>(model_update_available_);
  std::wstring label;
  if (count) {
    label = LocalText(L"更新 · ", L"更新 · ", L"Updates · ") +
            std::to_wstring(count) + LocalText(L" 项", L" 項", L"");
  } else {
    label = LocalText(L"检查更新", L"檢查更新", L"Check for updates");
  }
  check_button_accent_ = count != 0;
  ::SetWindowTextW(button, label.c_str());
  ::EnableWindow(button, TRUE);
  ::InvalidateRect(button, nullptr, TRUE);
}

void SwitcherSettingsDialog::UpdateLastCheckText() {
  std::wstring tag;
  SYSTEMTIME checked = {};
  SYSTEMTIME installed = {};
  HWND label = GetDlgItem(IDC_SCHEMA_LAST_CHECK);
  const bool has_check = WanxiangUpdateManager::LoadLastCheck(&tag, &checked);
  const bool has_install =
      WanxiangModelManager::LoadLastInstalledTime(&installed);
  if (!has_check && !has_install) {
    ::ShowWindow(label, SW_HIDE);
    return;
  }

  const auto value_of = [](const SYSTEMTIME& time) {
    FILETIME file_time = {};
    ULARGE_INTEGER value = {};
    if (::SystemTimeToFileTime(&time, &file_time)) {
      value.LowPart = file_time.dwLowDateTime;
      value.HighPart = file_time.dwHighDateTime;
    }
    return value.QuadPart;
  };
  const bool show_install =
      has_install && (!has_check || value_of(installed) > value_of(checked));
  const SYSTEMTIME& displayed = show_install ? installed : checked;
  wchar_t text[96] = {};
  swprintf_s(text,
             LocalText(show_install ? L"上次更新：%04u-%02u-%02u %02u:%02u"
                                    : L"上次检查：%04u-%02u-%02u %02u:%02u",
                       show_install ? L"上次更新：%04u-%02u-%02u %02u:%02u"
                                    : L"上次檢查：%04u-%02u-%02u %02u:%02u",
                       show_install ? L"Last updated: %04u-%02u-%02u %02u:%02u"
                                    : L"Last checked: %04u-%02u-%02u %02u:%02u")
                 .c_str(),
             displayed.wYear, displayed.wMonth, displayed.wDay, displayed.wHour,
             displayed.wMinute);
  ::SetWindowTextW(label, text);
  ::ShowWindow(label, SW_SHOW);
}

void SwitcherSettingsDialog::ShowUpdateList(const std::wstring& report) {
  WanxiangUpdateManager::Result result;
  result.success = true;
  result.update_available = scheme_update_available_ || model_update_available_;
  result.scheme_update_available = scheme_update_available_;
  result.model_update_available = model_update_available_;
  result.latest_tag = latest_release_tag_;
  result.edition = latest_scheme_release_.edition;
  result.installed_scheme_version =
      result.edition == WanxiangUpdateManager::SchemeEdition::Base
          ? WanxiangUpdateManager::LoadBaseSchemeVersion()
          : WanxiangUpdateManager::LoadInstalledSchemeVersion();
  result.latest_scheme_url = latest_scheme_release_.url;
  result.latest_scheme_sha256 = latest_scheme_release_.sha256;
  result.latest_scheme_size = latest_scheme_release_.size;
  result.latest_scheme_from_cnb = latest_scheme_release_.from_cnb;
  result.latest_model_sha256 = latest_model_sha256_;
  result.latest_model_size = latest_model_size_;
  PackageUpdateDialog dialog(result, report);
  if (dialog.DoModal(m_hWnd) != IDOK)
    return;
  const bool combined = dialog.selection().scheme && dialog.selection().model;
  if (combined)
    combined_update_pending_ = true;
  else if (dialog.selection().scheme)
    StartSchemeUpdate(latest_scheme_release_);
  if (!dialog.selection().model)
    return;
  std::wstring error;
  model_operation_failed_ = false;
  if (!latest_model_sha256_.empty() && latest_model_size_)
    model_manager_.ConfigureTarget(latest_model_sha256_, latest_model_size_);
  const bool started = model_manager_.Start(&error);
  if (!started) {
    combined_update_pending_ = false;
    ::MessageBoxW(
        m_hWnd, error.c_str(),
        LocalText(L"无法开始更新", L"無法開始更新", L"Unable to update")
            .c_str(),
        MB_OK | MB_ICONERROR);
  }
  UpdateModelUi();
  UpdateApplyButton();
  UpdateCheckButton();
  if (started && schema_list_.IsWindow())
    schema_list_.SetFocus();
}

void SwitcherSettingsDialog::StartSchemeUpdate(
    const WanxiangUpdateManager::SchemeRelease& release,
    bool with_model) {
  if (scheme_update_operation_)
    return;
  scheme_update_operation_ = std::make_shared<SchemeUpdateOperation>();
  scheme_update_operation_->edition = release.edition;
  scheme_update_operation_->with_model = with_model;
  ::EnableWindow(GetDlgItem(IDOK), FALSE);
  UpdateCheckButton();
  auto operation = scheme_update_operation_;
  std::thread([operation, release]() {
    WanxiangSchemeManager manager;
    manager.SetProgressCallback([operation](WanxiangSchemeManager::Phase phase,
                                            unsigned long long completed,
                                            unsigned long long total) {
      switch (phase) {
        case WanxiangSchemeManager::Phase::Downloading:
          operation->phase.store(SchemeUpdateOperation::Phase::Downloading);
          break;
        case WanxiangSchemeManager::Phase::Verifying:
          operation->phase.store(SchemeUpdateOperation::Phase::Verifying);
          break;
        case WanxiangSchemeManager::Phase::Extracting:
          operation->phase.store(SchemeUpdateOperation::Phase::Extracting);
          break;
        case WanxiangSchemeManager::Phase::Installing:
          operation->phase.store(SchemeUpdateOperation::Phase::Installing);
          break;
        case WanxiangSchemeManager::Phase::Preparing:
        default:
          operation->phase.store(SchemeUpdateOperation::Phase::Preparing);
          break;
      }
      operation->completed.store(completed);
      operation->total.store(total);
    });
    std::wstring error;
    if (!manager.PrepareAndInstall(release, &error)) {
      const std::wstring primary_error = error;
      WanxiangUpdateManager::SchemeRelease fallback;
      std::wstring fallback_error;
      if (!release.from_cnb ||
          !WanxiangUpdateManager::QueryGithubSchemeRelease(
              release.tag, &fallback, &fallback_error, release.edition) ||
          !manager.PrepareAndInstall(fallback, &fallback_error)) {
        operation->error = L"CNB 更新失败：" + primary_error;
        if (!fallback_error.empty())
          operation->error += L"\nGitHub 备用源失败：" + fallback_error;
        operation->done.store(true);
        return;
      }
    }
    operation->phase.store(SchemeUpdateOperation::Phase::Deploying);
    const auto deployment_started =
        std::filesystem::file_time_type::clock::now();
    Configurator configurator;
    // The scheme transaction stays open until deployment succeeds. Running the
    // bundled installer here would mistake it for an interrupted transaction
    // and roll back the files that were just installed.
    const bool deployed = configurator.UpdateWorkspace(false, false) == 0;
    const std::wstring deployment_error =
        deployed ? std::wstring() : CollectDeploymentErrors(deployment_started);
    if (!deployed &&
        (operation->with_model ||
         release.edition == WanxiangUpdateManager::SchemeEdition::Base)) {
      std::wstring rollback_error;
      operation->phase.store(SchemeUpdateOperation::Phase::RollingBack);
      operation->restored = manager.Rollback(&rollback_error);
      operation->error = operation->restored
                             ? L"重新部署失败，已恢复更新前的方案文件。"
                             : L"重新部署失败，无法恢复更新前的方案文件。";
      if (!deployment_error.empty())
        operation->error += L"\n\n部署失败原因：\n" + deployment_error;
      if (!rollback_error.empty())
        operation->error += L"\n" + rollback_error;
      operation->done.store(true);
      return;
    }
    operation->phase.store(SchemeUpdateOperation::Phase::Finalizing);
    if (!manager.Commit(&error)) {
      std::wstring rollback_error;
      operation->phase.store(SchemeUpdateOperation::Phase::RollingBack);
      operation->restored = manager.Rollback(&rollback_error) &&
                            configurator.UpdateWorkspace(false, false) == 0;
      operation->error =
          operation->restored
              ? L"无法完成输入方案安装记录，已恢复更新前的文件。"
              : L"输入方案安装记录和自动恢复均失败，请查看部署日志。";
      if (!error.empty())
        operation->error += L"\n" + error;
      if (!rollback_error.empty())
        operation->error += L"\n" + rollback_error;
      operation->done.store(true);
      return;
    }
    operation->success = true;
    operation->installed_tag = release.tag;
    if (!deployed) {
      operation->error = L"方案文件已更新，但重新部署未完成。";
      if (!deployment_error.empty())
        operation->error += L"\n\n部署失败原因：\n" + deployment_error;
      else
        operation->error +=
            L"\n\n部署日志未返回具体错误，请检查用户文件夹中的配置引用。";
    }
    operation->done.store(true);
  }).detach();
}

void SwitcherSettingsDialog::FinishSchemeUpdate() {
  if (!scheme_update_operation_ || !scheme_update_operation_->done.load())
    return;
  const auto operation = scheme_update_operation_;
  scheme_update_operation_.reset();
  if (operation->with_model) {
    std::wstring model_error;
    if (operation->success) {
      if (model_manager_.Commit(&model_error)) {
        pending_model_action_ = PendingModelAction::None;
        model_operation_failed_ = false;
        model_update_available_ = false;
      } else {
        // Deployment already used this model. Keep the installed file in place
        // so the running configuration still matches it; Apply can retry the
        // remaining installation bookkeeping.
        pending_model_action_ = PendingModelAction::Install;
        model_operation_failed_ = true;
        operation->error =
            L"方案和语法模型已重新部署，但语法模型安装记录未能完成；"
            L"请点击“应用”重试。";
        if (!model_error.empty())
          operation->error += L"\n" + model_error;
      }
    } else {
      std::wstring rollback_error;
      const bool restored = model_manager_.Rollback(&rollback_error);
      pending_model_action_ =
          restored ? PendingModelAction::None : PendingModelAction::Install;
      model_operation_failed_ = !restored;
      if (!rollback_error.empty())
        operation->error += L"\n语法模型恢复失败：" + rollback_error;
    }
    combined_update_pending_ = false;
    UpdateModelUi();
  }
  const auto notify = [&](const std::wstring& message,
                          const std::wstring& title, UINT flags) {
    if (close_after_apply_)
      LOG(INFO) << wtou8(title) << ": " << wtou8(message);
    else
      ::MessageBoxW(m_hWnd, message.c_str(), title.c_str(), flags);
  };
  if (operation->success) {
    scheme_update_available_ = false;
    WanxiangUpdateManager::StoreAvailableCount(model_update_available_ ? 1u
                                                                       : 0u);
    if (selected_schema_ < schemas_.size()) {
      ShowDetails(selected_schema_);
    }
    if (operation->error.empty()) {
      const auto scheme_name =
          operation->edition == WanxiangUpdateManager::SchemeEdition::Base
              ? LocalText(L"万象拼音 Base", L"萬象拼音 Base", L"Wanxiang Base")
              : LocalText(L"万象拼音 Lite", L"萬象拼音 Lite", L"Wanxiang Lite");
      notify(
          (scheme_name +
           LocalText(L" 已更新到 ", L" 已更新到 ", L" was updated to ") +
           operation->installed_tag +
           (operation->with_model
                ? LocalText(L"，语法模型也已安装，并已统一重新部署。",
                            L"，語法模型也已安裝，並已統一重新部署。",
                            L". The grammar model was installed and both were "
                            L"redeployed together.")
                : LocalText(L"，并已完成重新部署。", L"，並已完成重新部署。",
                            L" and redeployed."))),
          LocalText(L"输入方案更新完成", L"輸入方案更新完成",
                    L"Schema update complete"),
          MB_OK | MB_ICONINFORMATION);
    } else {
      notify(operation->error,
             (operation->with_model
                  ? LocalText(L"更新部分完成", L"更新部分完成",
                              L"Update partially complete")
                  : LocalText(L"方案文件已更新，部署未完成",
                              L"方案檔案已更新，部署未完成",
                              L"Schema files updated; deployment incomplete")),
             MB_OK | MB_ICONWARNING);
    }
  } else {
    notify(operation->error,
           LocalText(L"输入方案更新失败", L"輸入方案更新失敗",
                     L"Schema update failed"),
           MB_OK | MB_ICONERROR);
  }
  UpdateCheckButton();
  UpdateLastCheckText();
  UpdateApplyButton();
}

LRESULT SwitcherSettingsDialog::OnUpdateSettingsChanged(WORD,
                                                        WORD,
                                                        HWND,
                                                        BOOL&) {
  if (selected_schema_ >= schemas_.size())
    return 0;
  const auto& schema = schemas_[selected_schema_];
  if (schema.id != "wanxiang_lite")
    return 0;
  const int frequency = update_frequency_.GetCurSel();
  if (frequency != CB_ERR && frequency != selected_update_frequency_) {
    selected_update_frequency_ = frequency;
    update_frequency_modified_ =
        selected_update_frequency_ != initial_update_frequency_;
    modified_ = HasSchemaSelectionChanges() || input_mode_modified_ ||
                update_frequency_modified_;
    UpdateApplyButton();
  }
  ::RedrawWindow(update_frequency_, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_FRAME | RDW_UPDATENOW);
  return 0;
}

LRESULT SwitcherSettingsDialog::OnProjectLink(int,
                                              LPNMHDR notification,
                                              BOOL&) {
  const auto* link = reinterpret_cast<PNMLINK>(notification);
  if (!link)
    return 0;
  const std::wstring url(link->item.szUrl);
  if (url.rfind(L"https://github.com/amzxyz/rime-wanxiang", 0) != 0 &&
      url.rfind(L"https://cnb.cool/amzxyz/rime-wanxiang", 0) != 0) {
    return 0;
  }
  ShellExecuteW(m_hWnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  return 0;
}

LRESULT SwitcherSettingsDialog::OnUserFolderLink(int, LPNMHDR, BOOL&) {
  const auto folder = WeaselUserDataPath();
  std::error_code error;
  std::filesystem::create_directories(folder, error);
  if (error || reinterpret_cast<INT_PTR>(
                   ::ShellExecuteW(m_hWnd, L"open", folder.c_str(), nullptr,
                                   nullptr, SW_SHOWNORMAL)) <= 32) {
    ::MessageBoxW(
        m_hWnd,
        LocalText(L"无法打开用户文件夹，请检查路径是否可用。",
                  L"無法開啟使用者資料夾，請檢查路徑是否可用。",
                  L"Cannot open the user folder. Check that the path is "
                  L"available.")
            .c_str(),
        LocalText(L"用户文件夹", L"使用者資料夾", L"User folder").c_str(),
        MB_OK | MB_ICONERROR);
  }
  return 0;
}

LRESULT SwitcherSettingsDialog::OnInputModeChanged(WORD, WORD, HWND, BOOL&) {
  if (loading_input_mode_)
    return 0;
  const int selected = input_mode_.GetCurSel();
  if (selected == CB_ERR)
    return 0;
  const auto index = static_cast<size_t>(input_mode_.GetItemData(selected));
  if (index >= _countof(kInputModes))
    return 0;
  if (selected_input_mode_ != kInputModes[index].value) {
    selected_input_mode_ = kInputModes[index].value;
    input_mode_modified_ = selected_input_mode_ != initial_input_mode_;
    modified_ = HasSchemaSelectionChanges() || input_mode_modified_ ||
                update_frequency_modified_;
    UpdateApplyButton();
  }
  AdjustInputModeWidth();
  ::RedrawWindow(input_mode_, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_FRAME | RDW_UPDATENOW);
  return 0;
}

LRESULT SwitcherSettingsDialog::OnModelPrimary(WORD, WORD, HWND, BOOL&) {
  std::wstring error;
  model_operation_failed_ = false;
  const auto state = model_manager_.GetProgress().state;
  if (state == WanxiangModelManager::State::Transferred) {
    FinishModelDownload();
    return 0;
  }
  // The bundled checksum can predate the current model. Only a new download
  // needs a lookup. Resume an interrupted one against its original digest.
  if (state == WanxiangModelManager::State::NotInstalled) {
    if (update_check_)
      return 0;
    update_check_ = std::make_shared<UpdateCheck>();
    update_check_->for_initial_model = true;
    std::thread([check = update_check_]() {
      check->result.success = WanxiangUpdateManager::QueryLatestModel(
          &check->model, &check->result.error);
      check->done.store(true);
    }).detach();
    UpdateModelUi();
    UpdateCheckButton();
    return 0;
  }
  const bool success = state == WanxiangModelManager::State::Downloading
                           ? model_manager_.Pause(&error)
                           : model_manager_.Start(&error);
  if (!success) {
    ::MessageBoxW(
        m_hWnd, error.c_str(),
        LocalText(L"无法开始下载", L"無法開始下載", L"Unable to start download")
            .c_str(),
        MB_OK | MB_ICONERROR);
  }
  UpdateModelUi();
  if (success && schema_list_.IsWindow())
    schema_list_.SetFocus();
  return 0;
}

LRESULT SwitcherSettingsDialog::OnModelSecondary(WORD, WORD, HWND, BOOL&) {
  if (pending_model_action_ == PendingModelAction::Remove) {
    pending_model_action_ = PendingModelAction::None;
    model_operation_failed_ = false;
    UpdateApplyButton();
    UpdateModelUi();
    return 0;
  }

  const auto state = model_manager_.GetProgress().state;
  if (state == WanxiangModelManager::State::Downloading ||
      state == WanxiangModelManager::State::WaitingRetry ||
      state == WanxiangModelManager::State::Paused ||
      state == WanxiangModelManager::State::RestartRequired ||
      state == WanxiangModelManager::State::Error) {
    model_manager_.Cancel();
    combined_update_pending_ = false;
    model_operation_failed_ = false;
    UpdateModelUi();
    UpdateApplyButton();
    UpdateCheckButton();
    return 0;
  }

  const int answer = ::MessageBoxW(
      m_hWnd,
      LocalText(L"确定移除已安装的语法模型吗？",
                L"確定移除已安裝的語法模型嗎？",
                L"Remove the installed grammar model?")
          .c_str(),
      LocalText(L"移除语法模型", L"移除語法模型", L"Remove grammar model")
          .c_str(),
      MB_YESNO | MB_ICONQUESTION);
  if (answer != IDYES)
    return 0;

  pending_model_action_ = PendingModelAction::Remove;
  model_operation_failed_ = false;
  UpdateApplyButton();
  UpdateModelUi();
  return 0;
}

bool SwitcherSettingsDialog::ApplyChanges() {
  if (combined_update_pending_ || scheme_update_operation_)
    return false;
  const bool schema_selection_modified = HasSchemaSelectionChanges();
  if (!HasPendingChanges()) {
    UpdateApplyButton();
    return true;
  }
  std::vector<const char*> selection;
  if (schema_selection_modified && settings_ && !schemas_.empty()) {
    for (const auto& schema : schemas_) {
      if (schema.enabled)
        selection.push_back(schema.id.c_str());
    }
    if (selection.empty()) {
      MSG_BY_IDS(IDS_STR_ERR_AT_LEAST_ONE_SEL, IDS_STR_NOT_REGULAR,
                 MB_OK | MB_ICONEXCLAMATION);
      return false;
    }
  }
  if (input_mode_modified_) {
    std::wstring error;
    if (!SaveInputMode(selected_input_mode_, &error)) {
      RestorePersistedSettings();
      ::MessageBoxW(m_hWnd, error.c_str(),
                    LocalText(L"无法保存拼音方式", L"無法儲存拼音方式",
                              L"Cannot save input mode")
                        .c_str(),
                    MB_OK | MB_ICONERROR);
      return false;
    }
  }
  if (schema_selection_modified && settings_ && !schemas_.empty()) {
    api_->select_schemas(settings_, selection.data(),
                         static_cast<int>(selection.size()));
  }
  if (update_frequency_modified_ &&
      !SaveUpdateFrequency("wanxiang_lite", selected_update_frequency_)) {
    RestorePersistedSettings();
    ::MessageBoxW(m_hWnd,
                  LocalText(L"无法保存更新频率。", L"無法儲存更新頻率。",
                            L"The update frequency could not be saved.")
                      .c_str(),
                  LocalText(L"应用失败", L"套用失敗", L"Apply failed").c_str(),
                  MB_OK | MB_ICONERROR);
    return false;
  }
  if (schema_selection_modified && settings_ &&
      !api_->save_settings(reinterpret_cast<RimeCustomSettings*>(settings_))) {
    RestorePersistedSettings();
    ::MessageBoxW(
        m_hWnd,
        LocalText(L"无法保存输入方案设置。", L"無法儲存輸入方案設定。",
                  L"Schema settings could not be saved.")
            .c_str(),
        LocalText(L"应用失败", L"套用失敗", L"Apply failed").c_str(),
        MB_OK | MB_ICONERROR);
    return false;
  }
  if (switch_defaults_ != initial_switch_defaults_) {
    std::wstring error;
    if (!SavePendingSwitchDefaults(&error)) {
      const bool restored = RestorePersistedSettings();
      if (!restored)
        error += LocalText(L"\n恢复原配置失败，请检查用户文件夹。",
                           L"\n還原原設定失敗，請檢查使用者資料夾。",
                           L"\nCould not restore the original configuration.");
      ::MessageBoxW(
          m_hWnd, error.c_str(),
          LocalText(L"应用失败", L"套用失敗", L"Apply failed").c_str(),
          MB_OK | MB_ICONERROR);
      return false;
    }
  }
  const PendingModelAction model_action = pending_model_action_;
  SetApplyingUi(true);
  apply_operation_ = std::make_shared<ApplyOperation>();
  apply_operation_->model_action = model_action;
  try {
    std::thread([this, operation = apply_operation_, model_action]() {
      if (model_action == PendingModelAction::Remove &&
          !model_manager_.RemoveInstalled(&operation->model_operation_error)) {
        operation->model_operation_failed = true;
        operation->done.store(true);
        return;
      }
      Configurator configurator;
      operation->result = configurator.UpdateWorkspace(false);
      operation->done.store(true);
    }).detach();
  } catch (...) {
    apply_operation_.reset();
    RestorePersistedSettings();
    SetApplyingUi(false);
    UpdateApplyButton();
    ::MessageBoxW(
        m_hWnd,
        LocalText(L"无法启动后台应用任务，请稍后重试。",
                  L"無法啟動背景套用工作，請稍後重試。",
                  L"The background apply task could not start. Try again.")
            .c_str(),
        LocalText(L"应用失败", L"套用失敗", L"Apply failed").c_str(),
        MB_OK | MB_ICONERROR);
    return false;
  }
  return true;
}

void SwitcherSettingsDialog::SetApplyingUi(bool applying) {
  for (int id : {IDC_SCHEMA_LIST, IDC_INPUT_MODE, IDC_SCHEMA_UPDATE_SETTINGS,
                 IDC_MODEL_DOWNLOAD, IDC_MODEL_SECONDARY,
                 IDC_CHECK_SCHEME_UPDATES, IDC_SWITCH_DEFAULT_ENTRY}) {
    ::EnableWindow(GetDlgItem(id), applying ? FALSE : TRUE);
  }
  if (!applying && selected_schema_ < schemas_.size())
    ::EnableWindow(
        GetDlgItem(IDC_SWITCH_DEFAULT_ENTRY),
        !weasel::LoadSwitchGroups(rime_get_api(), schemas_[selected_schema_].id)
             .empty());
  ::SetWindowTextW(GetDlgItem(IDOK),
                   LocalText(applying ? L"正在应用…" : L"应用",
                             applying ? L"正在套用…" : L"套用",
                             applying ? L"Applying…" : L"Apply")
                       .c_str());
  ::EnableWindow(GetDlgItem(IDOK), FALSE);
  if (!applying) {
    UpdateCheckButton();
    UpdateModelUi();
  }
  settings_navigation::NotifyHostStateChanged(m_hWnd);
}

void SwitcherSettingsDialog::FinishApply() {
  if (!apply_operation_ || !apply_operation_->done.load())
    return;
  const int deployment_result = apply_operation_->result;
  const PendingModelAction model_action = apply_operation_->model_action;
  const bool model_operation_failed = apply_operation_->model_operation_failed;
  const std::wstring model_operation_error =
      apply_operation_->model_operation_error;
  apply_operation_.reset();
  bool success = !model_operation_failed && deployment_result == 0;
  if (model_operation_failed) {
    const bool settings_restored = RestorePersistedSettings();
    model_operation_failed_ = true;
    std::wstring message = model_operation_error;
    if (!settings_restored) {
      message += LocalText(
          L"\n同时无法恢复先前的设置，请保留当前文件并查看部署日志。",
          L"\n同時無法恢復先前的設定，請保留目前檔案並查看部署記錄。",
          L"\nThe previous settings could not be restored. Keep the current "
          L"files and review the deployment log.");
    }
    if (!close_after_apply_) {
      ::MessageBoxW(m_hWnd, message.c_str(),
                    LocalText(L"无法移除语法模型", L"無法移除語法模型",
                              L"Unable to remove grammar model")
                        .c_str(),
                    MB_OK | MB_ICONERROR);
    } else {
      LOG(ERROR) << "Background model removal failed after the settings "
                    "window closed: "
                 << wtou8(message);
    }
  } else if (!success) {
    const bool had_pending_model = model_action != PendingModelAction::None;
    std::wstring rollback_error;
    const bool file_restored =
        !had_pending_model || model_manager_.Rollback(&rollback_error);
    const bool settings_restored = RestorePersistedSettings();
    Configurator configurator;
    const bool previous_state_deployed =
        configurator.UpdateWorkspace(false) == 0;
    const bool restored =
        file_restored && settings_restored && previous_state_deployed;
    if (restored) {
      pending_model_action_ = PendingModelAction::None;
      model_operation_failed_ = model_action == PendingModelAction::Install;
    } else if (had_pending_model) {
      model_operation_failed_ = true;
    }
    std::wstring message;
    if (!restored) {
      message = LocalText(
          L"重新部署和自动恢复均失败，请保留当前文件并查看部署日志。",
          L"重新部署和自動恢復均失敗，請保留目前檔案並查看部署記錄。",
          L"Deployment and automatic recovery both failed. Keep the current "
          L"files and review the deployment log.");
    } else if (model_action == PendingModelAction::Install) {
      message = LocalText(
          L"重新部署失败，设置和语法模型已经恢复。下载缓存已保留，可重试。",
          L"重新部署失敗，設定和語法模型已經恢復。下載快取已保留，可重試。",
          L"Deployment failed. Settings and the previous grammar model were "
          L"restored, and the download cache was kept.");
    } else if (model_action == PendingModelAction::Remove) {
      message = LocalText(
          L"重新部署失败，设置和语法模型已经恢复，可重试移除。",
          L"重新部署失敗，設定和語法模型已經恢復，可重試移除。",
          L"Deployment failed. Settings and the grammar model were restored; "
          L"the removal can be retried.");
    } else {
      message = LocalText(L"重新部署失败，设置已经恢复。",
                          L"重新部署失敗，設定已經恢復。",
                          L"Deployment failed and settings were restored.");
    }
    if (!rollback_error.empty())
      message += L"\n" + rollback_error;
    if (!close_after_apply_) {
      ::MessageBoxW(
          m_hWnd, message.c_str(),
          LocalText(L"应用失败", L"套用失敗", L"Apply failed").c_str(),
          MB_OK | MB_ICONERROR);
    } else {
      LOG(ERROR) << "Background deployment failed after the settings window "
                    "closed: "
                 << wtou8(message);
    }
  }
  if (success && model_action != PendingModelAction::None) {
    std::wstring commit_error;
    if (!model_manager_.Commit(&commit_error)) {
      std::wstring rollback_error;
      const bool file_restored = model_manager_.Rollback(&rollback_error);
      const bool settings_restored = RestorePersistedSettings();
      Configurator configurator;
      const bool previous_state_deployed =
          configurator.UpdateWorkspace(false) == 0;
      const bool restored =
          file_restored && settings_restored && previous_state_deployed;
      if (restored) {
        pending_model_action_ = PendingModelAction::None;
        model_operation_failed_ = model_action == PendingModelAction::Install;
      } else {
        model_operation_failed_ = true;
      }
      std::wstring message =
          restored
              ? LocalText(
                    L"语法模型已经部署，但无法完成安装记录，原文件已经恢复。",
                    L"語法模型已經部署，但無法完成安裝記錄，原檔案已經恢復。",
                    L"The grammar model was deployed, but installation "
                    L"could not be finalized. The previous grammar model "
                    L"was restored.")
              : LocalText(
                    L"语法模型已经部署，但安装记录和自动恢复均失败，请查看部署"
                    L"日志"
                    L"。",
                    L"語法模型已經部署，但安裝記錄和自動恢復均失敗，請查看部署"
                    L"記錄"
                    L"。",
                    L"The grammar model was deployed, but finalization and "
                    L"automatic recovery failed. Review the deployment log.");
      if (!commit_error.empty())
        message += L"\n" + commit_error;
      if (!rollback_error.empty())
        message += L"\n" + rollback_error;
      if (!close_after_apply_) {
        ::MessageBoxW(
            m_hWnd, message.c_str(),
            LocalText(L"应用失败", L"套用失敗", L"Apply failed").c_str(),
            MB_OK | MB_ICONERROR);
      } else {
        LOG(ERROR) << "Unable to finalize the background model deployment: "
                   << wtou8(message);
      }
      success = false;
    } else {
      pending_model_action_ = PendingModelAction::None;
      model_operation_failed_ = false;
      model_update_available_ = false;
      WanxiangUpdateManager::StoreAvailableCount(scheme_update_available_ ? 1u
                                                                          : 0u);
      UpdateCheckButton();
      UpdateLastCheckText();
      UpdateModelUi();
    }
  }
  if (success) {
    CommitAppliedBaseline();
    modified_ = false;
    input_mode_modified_ = false;
    update_frequency_modified_ = false;
  }
  SetApplyingUi(false);
  UpdateApplyButton();
  if (close_after_apply_) {
    KillTimer(kModelTimer);
    if (settings_navigation::RequestClose(m_hWnd, IDCANCEL))
      return;
    EndDialog(IDCANCEL);
  }
}

LRESULT SwitcherSettingsDialog::OnOK(WORD, WORD, HWND, BOOL&) {
  if (settings_navigation::RequestApply(m_hWnd))
    return 0;
  ApplyChanges();
  return 0;
}

LRESULT SwitcherSettingsDialog::OnSwitchDefaults(WORD, WORD, HWND, BOOL&) {
  if (selected_schema_ >= schemas_.size() || apply_operation_)
    return 0;
  const auto& schema_id = schemas_[selected_schema_].id;
  auto groups = weasel::LoadSwitchGroups(rime_get_api(), schema_id);
  if (groups.empty())
    return 0;
  if (!initial_switch_defaults_.count(schema_id)) {
    const auto path = WeaselUserDataPath() / u8tow(schema_id + ".custom.yaml");
    auto loaded = ReadSwitchDefaults(path);
    initial_switch_defaults_[schema_id] = loaded;
    switch_defaults_[schema_id] = std::move(loaded);
  }
  std::map<int, int> base_resets;
  const bool has_base_schema = ReadBaseSwitchResets(schema_id, &base_resets);
  for (auto& group : groups) {
    const auto base = base_resets.find(group.index);
    if (has_base_schema)
      group.reset = base == base_resets.end() ? -1 : base->second;
    else if (switch_defaults_[schema_id].count(group.index))
      group.reset = -1;
  }
  auto values = switch_defaults_[schema_id];
  SwitchDefaultsDialog dialog(groups, &values);
  if (dialog.DoModal(m_hWnd) == IDOK) {
    switch_defaults_[schema_id] = std::move(values);
    UpdateApplyButton();
  }
  return 0;
}

LRESULT SwitcherSettingsDialog::OnSchemaListItemChanged(int,
                                                        LPNMHDR notification,
                                                        BOOL&) {
  auto* item = reinterpret_cast<LPNMLISTVIEW>(notification);
  if (!loaded_ || !item || item->iItem < 0 ||
      item->iItem >= schema_list_.GetItemCount()) {
    return 0;
  }
  const size_t index =
      static_cast<size_t>(schema_list_.GetItemData(item->iItem));
  if (index >= schemas_.size())
    return 0;

  if ((item->uNewState & LVIS_STATEIMAGEMASK) !=
      (item->uOldState & LVIS_STATEIMAGEMASK)) {
    schemas_[index].enabled = schema_list_.GetCheckState(item->iItem) != FALSE;
    modified_ = HasSchemaSelectionChanges() || input_mode_modified_ ||
                update_frequency_modified_;
    UpdateApplyButton();
    if (selected_schema_ == index)
      ShowDetails(index);
  }
  if ((item->uNewState & LVIS_SELECTED) && !(item->uOldState & LVIS_SELECTED)) {
    ShowDetails(index);
  }
  return 0;
}
