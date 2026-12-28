#include "stdafx.h"
#include "InitialModelSetup.h"
#include "SettingsNavigation.h"
#include "WanxiangUpdateManager.h"
#include <WeaselSwitches.h>
#include <atomic>
#include <thread>

namespace initial_model {
namespace {
using settings_navigation::LocalText;
using State = WanxiangModelManager::State;

bool ModelMissing() {
  std::error_code ec;
  const auto path = WeaselUserDataPath() / L"wanxiang-lts-zh-hans.gram";
  return !std::filesystem::exists(path, ec) && !ec;
}

HRESULT CALLBACK
ChoiceCallback(HWND window, UINT message, WPARAM checked, LPARAM, LONG_PTR) {
  if (message == TDN_VERIFICATION_CLICKED)
    ::SendMessageW(window, TDM_ENABLE_BUTTON, IDYES, checked);
  return S_OK;
}

bool Confirm(HWND owner, const std::wstring& title) {
  const auto text = LocalText(
      L"语法模型可改善长句输入和上下文预测。下载约 400 "
      L"MB，实际大小以最新版本为准。\n\n"
      L"优先使用 CNB 国内源，连接失败时尝试 GitHub。跳过后仍可正常输入，"
      L"稍后可在「输入法设定 → 输入方案与语法模型」中下载。",
      L"語法模型可改善長句輸入和上下文預測。下載約 400 "
      L"MB，實際大小以最新版本為準。\n\n"
      L"優先使用 CNB，連線失敗時嘗試 GitHub。略過後仍可正常輸入，"
      L"稍後可在「輸入法設定 → 輸入方案與語法模型」中下載。",
      L"Improve long phrases and context prediction with an optional download "
      L"of about 400 MB. CNB is preferred, with GitHub as a fallback.\n\n"
      L"You can also download it later in Input schemes and grammar models.");
  const auto label =
      LocalText(L"安装万象简体 LTS 语法模型（推荐）",
                L"安裝萬象簡體 LTS 語法模型（建議）",
                L"Install Wanxiang Simplified LTS (recommended)");
  const auto yes =
      LocalText(L"下载并安装", L"下載並安裝", L"Download and install");
  const auto skip = LocalText(L"跳过", L"略過", L"Skip");
  const TASKDIALOG_BUTTON buttons[] = {{IDCANCEL, skip.c_str()},
                                       {IDYES, yes.c_str()}};
  TASKDIALOGCONFIG dialog{};
  dialog.cbSize = sizeof(dialog);
  dialog.hwndParent = owner;
  dialog.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION |
                   TDF_POSITION_RELATIVE_TO_WINDOW |
                   TDF_VERIFICATION_FLAG_CHECKED;
  dialog.pszWindowTitle = title.c_str();
  dialog.pszMainInstruction = title.c_str();
  dialog.pszContent = text.c_str();
  dialog.pszVerificationText = label.c_str();
  dialog.cButtons = _countof(buttons);
  dialog.pButtons = buttons;
  dialog.nDefaultButton = IDYES;
  dialog.pfCallback = ChoiceCallback;
  BOOL checked = TRUE;
  int choice = IDCANCEL;
  return SUCCEEDED(::TaskDialogIndirect(&dialog, &choice, nullptr, &checked)) &&
         choice == IDYES && checked;
}

struct Lookup {
  WanxiangUpdateManager::ModelRelease release;
  std::wstring error;
  std::atomic<bool> done{false};
};

struct Download {
  WanxiangModelManager& manager;
  std::shared_ptr<Lookup> lookup;
  std::wstring error;
  bool started = false;
  bool transferred = false;
  bool busy = false;
  std::wstring last_status;

  bool Poll(HWND window) {
    if (!started) {
      if (!lookup->done.load())
        return true;
      const auto& target = lookup->release;
      if (!ModelMissing() ||
          !manager.ConfigureTarget(target.sha256, target.size)) {
        error = lookup->error;
        return false;
      }
      WanxiangUpdateManager::SaveLastModel(target);
      if (!manager.Start(&error, target.from_github))
        return false;
      started = true;
    }
    const auto progress = manager.GetProgress();
    if (progress.state == State::Transferred) {
      transferred = true;
      return false;
    }
    if (manager.TryGithubFallback(progress))
      return true;
    if (progress.state != State::Downloading) {
      error = progress.error.empty()
                  ? LocalText(L"下载中断，请重试。", L"下載中斷，請重試。",
                              L"Download interrupted. Please retry.")
                  : progress.error;
      return false;
    }
    wchar_t text[160] = {};
    swprintf_s(text, L"%s  ·  %.1f / %.1f MB",
               manager.UsingGithub() ? L"GitHub" : L"CNB",
               progress.transferred / 1e6, progress.total / 1e6);
    if (last_status != text) {
      last_status = text;
      ::SendMessageW(window, TDM_UPDATE_ELEMENT_TEXT, TDE_CONTENT,
                     reinterpret_cast<LPARAM>(last_status.c_str()));
    }
    if (progress.total)
      ::SendMessageW(
          window, TDM_SET_PROGRESS_BAR_POS,
          static_cast<WPARAM>(100.0 * progress.transferred / progress.total),
          0);
    return true;
  }

  static HRESULT CALLBACK
  Callback(HWND window, UINT message, WPARAM, LPARAM, LONG_PTR data) {
    auto& self = *reinterpret_cast<Download*>(data);
    if (message == TDN_BUTTON_CLICKED && self.busy)
      return S_FALSE;
    if (message != TDN_TIMER || self.busy)
      return S_OK;
    self.busy = true;
    const bool pending = self.Poll(window);
    self.busy = false;
    if (!pending)
      ::SendMessageW(window, TDM_CLICK_BUTTON, IDCANCEL, 0);
    return S_OK;
  }

  bool Run(HWND owner, const std::wstring& title) {
    const auto label =
        LocalText(L"跳过，稍后下载", L"略過，稍後下載", L"Skip for now");
    const auto checking =
        LocalText(L"正在获取最新模型信息…", L"正在取得最新模型資訊…",
                  L"Checking for the latest model…");
    const TASKDIALOG_BUTTON button{IDCANCEL, label.c_str()};
    TASKDIALOGCONFIG dialog{};
    dialog.cbSize = sizeof(dialog);
    dialog.hwndParent = owner;
    dialog.dwFlags = TDF_POSITION_RELATIVE_TO_WINDOW | TDF_SHOW_PROGRESS_BAR |
                     TDF_ALLOW_DIALOG_CANCELLATION | TDF_CALLBACK_TIMER;
    dialog.pszWindowTitle = title.c_str();
    dialog.pszMainInstruction = title.c_str();
    dialog.pszContent = checking.c_str();
    dialog.cButtons = 1;
    dialog.pButtons = &button;
    dialog.pfCallback = Callback;
    dialog.lpCallbackData = reinterpret_cast<LONG_PTR>(this);
    // A skipped lookup can finish independently. It never owns a HWND,
    // a BITS job, or any state that writes to the user's profile.
    std::thread([query = lookup] {
      WanxiangUpdateManager::QueryLatestModel(&query->release, &query->error);
      query->done.store(true);
    }).detach();
    if (FAILED(::TaskDialogIndirect(&dialog, nullptr, nullptr, nullptr)))
      error = LocalText(L"无法打开下载进度窗口。", L"無法開啟下載進度視窗。",
                        L"Unable to open the progress window.");
    if (started && !transferred)
      manager.Pause(nullptr);
    return transferred;
  }
};
}  // namespace

std::unique_ptr<WanxiangModelManager> Offer(HWND owner,
                                            bool fresh_base,
                                            bool interactive,
                                            bool preview) {
  if (!ShouldOffer(fresh_base, interactive, preview, ModelMissing()))
    return nullptr;
  const auto title = LocalText(L"安装万象语法模型", L"安裝萬象語法模型",
                               L"Install Wanxiang grammar model");
  if (!Confirm(owner, title) || !ModelMissing())
    return nullptr;
  auto manager = std::make_unique<WanxiangModelManager>();
  while (ModelMissing()) {
    Download download{*manager, std::make_shared<Lookup>()};
    if (download.Run(owner, title)) {
      if (manager->CompleteAndInstall(&download.error, {}, nullptr, true))
        return manager;
    } else if (download.error.empty()) {
      break;
    }
    if (!ModelMissing())
      break;
    const auto retry = LocalText(
        L"语法模型安装未完成。选择“重试”继续，或选择“取消”跳过模型并继续安装输"
        L"入法。",
        L"語法模型安裝未完成。選擇「重試」繼續，或選擇「取消」略過模型並繼續安"
        L"裝輸入法。",
        L"Retry the grammar model download or cancel to continue without it.");
    if (::MessageBoxW(owner, (retry + L"\n\n" + download.error).c_str(),
                      title.c_str(),
                      MB_RETRYCANCEL | MB_ICONWARNING) != IDRETRY)
      break;
  }
  return nullptr;
}

void Finish(HWND owner, WanxiangModelManager& manager, bool deployed) {
  std::wstring error;
  if (!deployed) {
    // A user may have replaced the file while Rime was deploying.
    if (manager.GetProgress().state == State::Installed &&
        !manager.Rollback(&error))
      LOG(ERROR) << "Grammar model rollback failed: " << wtou8(error);
    return;
  }
  auto* api = rime_get_api();
  RimeConfig config{};
  bool configured = false;
  if (api->schema_open("wanxiang", &config)) {
    configured = weasel::SwitchConfigString(api, &config, "grammar/language") ==
                 WanxiangModelManager::kGrammarLanguage;
    api->config_close(&config);
  }
  const bool verified = manager.GetProgress().state == State::Installed;
  if (verified && manager.Commit(&error) && configured)
    return;
  const auto warning = verified && !configured
                           ? LocalText(
                                 L"模型已安装，但部署后的万象方案未引用该模型。"
                                 L"请检查方案中的 grammar/language 设置。",
                                 L"模型已安裝，但部署後的萬象方案未引用該模型。"
                                 L"請檢查方案中的 grammar/language 設定。",
                                 L"The installed model is not referenced by "
                                 L"Wanxiang. Check grammar/language.")
                           : LocalText(
                                 L"安装后的模型未通过校验。请在「输入方案与语法"
                                 L"模型」中重新下载。",
                                 L"安裝後的模型未通過校驗。請在「輸入方案與語法"
                                 L"模型」中重新下載。",
                                 L"Model verification failed. Download it "
                                 L"again in Input schemes and grammar models.");
  ::MessageBoxW(owner, warning.c_str(), L"Weasel", MB_ICONWARNING);
}
}  // namespace initial_model
