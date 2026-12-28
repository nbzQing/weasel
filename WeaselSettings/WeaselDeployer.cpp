// WeaselDeployer.cpp : Defines the entry point for the application.
//
#include "stdafx.h"
#include <WeaselUtility.h>
#include <WeaselColorScheme.h>
#include <WeaselUserSettings.h>
#include <array>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include "WeaselDeployer.h"
#include "Configurator.h"
#include "InitialProfileImport.h"
#include "InitialModelSetup.h"
#include "SettingsNavigation.h"
#include "WanxiangModelManager.h"
#include "WanxiangUpdateManager.h"
#include "InputMethodIcon.h"
#include <ShellScalingApi.h>

#pragma comment(lib, "Shcore.lib")
#pragma comment(lib, "Comctl32.lib")

CAppModule _Module;

static int Run(LPTSTR lpCmdLine,
               const std::filesystem::path& optional_profile,
               HWND installer);

namespace {
constexpr std::uintmax_t kSettingsWarmFileLimit = 2 * 1024 * 1024;
constexpr size_t kSettingsWarmFileCount = 256;

bool ConfirmInitialProfile(HWND owner) {
  using settings_navigation::LocalText;
  const auto title =
      LocalText(L"复制预设文件", L"複製預設檔案", L"Copy preset files");
  const auto heading =
      LocalText(L"是否复制这组预设文件？", L"是否複製這組預設檔案？",
                L"Copy these preset files?");
  const auto content = LocalText(
      L"万象 Base 默认使用全拼。复制后，每页显示 6 个候选，并使用预设的配色、"
      L"字体、布局、应用输入偏好和示例短语。字体需在本机安装。\n\n"
      L"独立符号词库在「表情」关闭时也可使用，例如输入 pingguo 可选 🍎。\n\n"
      L"选择「跳过」仍会安装万象 Base 全拼。接下来可单独选择语法模型。",
      L"萬象 Base 預設使用全拼。複製後，每頁顯示 6 個候選，並使用預設的配色、"
      L"字型、版面、應用程式輸入偏好和範例短語。字型需在本機安裝。\n\n"
      L"獨立符號詞庫在「表情」關閉時也可使用，例如輸入 pingguo 可選 🍎。\n\n"
      L"選擇「略過」仍會安裝萬象 Base 全拼。接下來可單獨選擇語法模型。",
      L"Wanxiang Base uses full pinyin. Presets include six candidates per "
      L"page, "
      L"colors, fonts, layout, per-app settings and sample phrases. Fonts are "
      L"not included.\n\nThe extra dictionary works even with Emoji off. "
      L"Type pingguo for 🍎.\n\nSkip to keep standard full pinyin. "
      L"You can choose the grammar model next.");
  const auto import =
      LocalText(L"复制并继续", L"複製並繼續", L"Copy and continue");
  const auto skip = LocalText(L"跳过", L"略過", L"Skip");
  const auto show_files =
      LocalText(L"查看预设文件清单", L"查看預設檔案清單", L"View preset files");
  const auto hide_files =
      LocalText(L"收起文件清单", L"收起檔案清單", L"Hide the file list");
  auto files =
      LocalText(L"以下路径相对于用户文件夹", L"以下路徑相對於使用者資料夾",
                L"Paths relative to the user folder");
  for (const auto* file : initial_profile::kFiles) {
    files += L'\n';
    files += file;
  }
  const TASKDIALOG_BUTTON buttons[] = {{IDYES, import.c_str()},
                                       {IDCANCEL, skip.c_str()}};
  TASKDIALOGCONFIG dialog{};
  dialog.cbSize = sizeof(dialog);
  dialog.hwndParent = owner;
  dialog.dwFlags =
      TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
  dialog.pszWindowTitle = title.c_str();
  dialog.pszMainInstruction = heading.c_str();
  dialog.pszMainIcon = TD_INFORMATION_ICON;
  dialog.pszContent = content.c_str();
  dialog.pszExpandedInformation = files.c_str();
  dialog.pszCollapsedControlText = show_files.c_str();
  dialog.pszExpandedControlText = hide_files.c_str();
  dialog.cButtons = _countof(buttons);
  dialog.pButtons = buttons;
  dialog.nDefaultButton = IDCANCEL;
  int selected = IDCANCEL;
  return SUCCEEDED(
             ::TaskDialogIndirect(&dialog, &selected, nullptr, nullptr)) &&
         selected == IDYES;
}

bool IsSettingsMetadata(const std::filesystem::path& path) {
  const std::wstring name = path.filename().wstring();
  if (name == L"default.yaml" || name == L"default.custom.yaml" ||
      name == L"weasel.yaml" || name == L"weasel.custom.yaml") {
    return true;
  }
  constexpr wchar_t suffix[] = L".schema.yaml";
  return name.size() >= _countof(suffix) - 1 &&
         name.compare(name.size() - (_countof(suffix) - 1),
                      _countof(suffix) - 1, suffix) == 0;
}

void WarmSettingsDirectory(const std::filesystem::path& directory,
                           size_t* warmed_files) {
  if (!warmed_files || *warmed_files >= kSettingsWarmFileCount)
    return;
  std::error_code error;
  for (std::filesystem::directory_iterator iterator(directory, error), end;
       !error && iterator != end && *warmed_files < kSettingsWarmFileCount;
       iterator.increment(error)) {
    const auto& entry = *iterator;
    if (!entry.is_regular_file(error) || error ||
        !IsSettingsMetadata(entry.path())) {
      error.clear();
      continue;
    }
    const auto size = entry.file_size(error);
    if (error || size > kSettingsWarmFileLimit) {
      error.clear();
      continue;
    }
    std::ifstream input(entry.path(), std::ios::binary);
    std::array<char, 64 * 1024> buffer{};
    while (input)
      input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    ++*warmed_files;
  }
}

void WarmSettingsMetadata() {
  const ULONGLONG started = ::GetTickCount64();
  size_t warmed_files = 0;
  const auto shared = WeaselSharedDataPath();
  const auto user = WeaselUserDataPath();
  WarmSettingsDirectory(shared, &warmed_files);
  WarmSettingsDirectory(user, &warmed_files);
  WarmSettingsDirectory(user / L"build", &warmed_files);
  LOG(INFO) << "Warmed " << warmed_files << " settings metadata files in "
            << (::GetTickCount64() - started) << " ms.";
}
}  // namespace

int APIENTRY _tWinMain(HINSTANCE hInstance,
                       HINSTANCE hPrevInstance,
                       LPTSTR lpCmdLine,
                       int nCmdShow) {
  UNREFERENCED_PARAMETER(hPrevInstance);

  // The elevated branding writer is independent of the running settings UI:
  // no deployer mutex, Rime initialization, user-profile writes or windows.
  int argument_count = 0;
  LPWSTR* arguments =
      ::CommandLineToArgvW(::GetCommandLineW(), &argument_count);
  if (arguments && argument_count >= 2 &&
      !wcscmp(arguments[1], L"/input-method-icon")) {
    DWORD result = ERROR_INVALID_PARAMETER;
    try {
      if (argument_count == 3)
        result = input_method_icon::ApplyElevated(arguments[2]);
    } catch (const std::exception&) {
      result = ERROR_GEN_FAILURE;
    }
    ::LocalFree(arguments);
    return static_cast<int>(result);
  }
  std::filesystem::path optional_profile;
  HWND installer = nullptr;
  if (arguments && argument_count == 4 &&
      !wcscmp(arguments[1], L"/install-custom-profile")) {
    optional_profile = arguments[2];
    installer = reinterpret_cast<HWND>(
        static_cast<UINT_PTR>(std::wcstoull(arguments[3], nullptr, 10)));
    if (!::IsWindow(installer))
      installer = nullptr;
  }
  if (arguments)
    ::LocalFree(arguments);

  // Establish DPI awareness before any window, font, or dialog resource is
  // created.  The project setting alone did not emit a manifest resource in
  // the packaged executable, which left Windows bitmap-scaling this UI.
  LoadWeaselLogLevelFromRegistry();
  ::SetProcessDpiAwareness(PROCESS_PER_MONITOR_DPI_AWARE);

  LANGID langId = get_language_id();
  SetThreadUILanguage(langId);
  SetThreadLocale(langId);

  HRESULT hRes = ::CoInitialize(NULL);
  // If you are running on NT 4.0 or higher you can use the following call
  // instead to make the EXE free threaded. This means that calls come in on a
  // random RPC thread.
  // HRESULT hRes = ::CoInitializeEx(NULL, COINIT_MULTITHREADED);
  ATLASSERT(SUCCEEDED(hRes));

  // this resolves ATL window thunking problem when Microsoft Layer for Unicode
  // (MSLU) is used
  ::DefWindowProc(NULL, 0, 0, 0L);

  AtlInitCommonControls(ICC_BAR_CLASSES | ICC_TAB_CLASSES | ICC_LINK_CLASS);

  hRes = _Module.Init(NULL, hInstance);
  ATLASSERT(SUCCEEDED(hRes));

  CreateDirectory(WeaselUserDataPath().c_str(), NULL);

  int ret = 0;
  // The automatic package check is a network operation started by the tray
  // service during sign-in.  It must not own the deployer UI lock: on a cold
  // boot that made the first /input process exit before creating a window.
  const bool package_check =
      lpCmdLine && !wcscmp(L"/package-update-check", lpCmdLine);
  HANDLE hMutex = CreateMutex(NULL, TRUE,
                              package_check ? L"WeaselPackageUpdateCheckMutex"
                                            : L"WeaselDeployerExclusiveMutex");
  if (!hMutex) {
    ret = 1;
  } else if (GetLastError() == ERROR_ALREADY_EXISTS) {
    // A duplicate scheduled check has no work to do.  Interactive deployer
    // commands retain the existing single-instance error semantics.
    ret = package_check ? 0 : 1;
  } else {
    ret = Run(lpCmdLine, optional_profile, installer);
  }

  if (hMutex) {
    CloseHandle(hMutex);
  }
  _Module.Term();
  ::CoUninitialize();

  return ret;
}

static int Run(LPTSTR lpCmdLine,
               const std::filesystem::path& optional_profile,
               HWND installer) {
  Configurator configurator;

  if (!optional_profile.empty() || !wcscmp(lpCmdLine, L"/install") ||
      !wcscmp(lpCmdLine, L"/install-preserve")) {
    const auto user = WeaselUserDataPath();
    bool seed_base = wcscmp(lpCmdLine, L"/install-preserve") != 0 &&
                     initial_profile::IsEmptyProfile(user);
    bool imported = false;
    if (seed_base && !optional_profile.empty() &&
        initial_profile::CanOffer(optional_profile, user) &&
        ConfirmInitialProfile(installer)) {
      const auto result = initial_profile::Import(optional_profile, user);
      imported = result == initial_profile::ImportResult::Imported;
      if (result == initial_profile::ImportResult::CleanupFailed) {
        LOG(ERROR) << "Unable to remove incomplete initial profile import.";
        const auto message = settings_navigation::LocalText(
            L"自定义配置未能完整导入，请检查用户文件夹后重新安装。",
            L"自訂設定未能完整匯入，請檢查使用者資料夾後重新安裝。",
            L"The custom profile could not be fully imported. Check your user "
            L"folder before reinstalling.");
        MSG_ID_CAP(message.c_str(), IDS_STR_WEASEL, MB_OK | MB_ICONERROR);
        return 1;
      }
      if (result == initial_profile::ImportResult::RolledBack) {
        const auto message = settings_navigation::LocalText(
            L"无法导入自定义配置。安装将使用默认配置继续。",
            L"無法匯入自訂設定。安裝將使用預設設定繼續。",
            L"The custom profile could not be imported. The installer will "
            L"continue with the defaults.");
        MSG_ID_CAP(message.c_str(), IDS_STR_WEASEL, MB_OK | MB_ICONWARNING);
      }
    }
    // Recheck after the dialog, before Rime can create placeholder YAML files.
    seed_base =
        seed_base && (imported || initial_profile::IsEmptyProfile(user));
    const bool preview = weasel::IsSettingsPreviewMode();
    // Only the interactive, fresh Base installation supplies a preset path.
    // The model choice is independent of whether the presets were accepted.
    auto model = initial_model::Offer(installer, seed_base,
                                      !optional_profile.empty(), preview);
    configurator.Initialize(false);
    const int result = configurator.UpdateWorkspace(!preview, seed_base);
    if (model)
      initial_model::Finish(installer, *model, result == 0);
    return result;
  }

  if (!wcscmp(L"/model-download-complete", lpCmdLine)) {
    WanxiangModelManager model_manager;
    const auto progress = model_manager.GetProgress();
    if (progress.state != WanxiangModelManager::State::Transferred) {
      LOG(ERROR)
          << "Wanxiang model completion invoked without a transferred job.";
      return 1;
    }
    std::wstring error;
    if (!model_manager.CompleteDownload(&error)) {
      LOG(ERROR) << "Failed to finalize the Wanxiang model download: "
                 << wtou8(error);
      return 1;
    }
    return 0;
  }

  if (!wcscmp(L"/package-update-check", lpCmdLine)) {
    // This process is launched hidden after the tray is ready.  Reading the
    // small settings metadata here primes the OS file cache for the first
    // interactive settings launch without calling librime off its UI thread.
    const auto user = WeaselUserDataPath();
    const auto shared = WeaselSharedDataPath();
    const auto installed = [](const fs::path& dir) {
      return GetFileAttributesW((dir / L"wanxiang.schema.yaml").c_str()) !=
                 INVALID_FILE_ATTRIBUTES ||
             GetFileAttributesW((dir / L"wanxiang_lite.schema.yaml").c_str()) !=
                 INVALID_FILE_ATTRIBUTES;
    };
    if (!installed(user) && !installed(shared))
      return 0;
    WarmSettingsMetadata();
    const auto frequency =
        WanxiangUpdateManager::LoadFrequency("wanxiang_lite");
    if (!WanxiangUpdateManager::IsAutomaticCheckDue(frequency))
      return 0;
    const auto result = WanxiangUpdateManager::CheckNow();
    if (!result.success) {
      LOG(ERROR) << "Automatic Wanxiang update check failed: "
                 << wtou8(result.error);
      return 1;
    }
    if (result.scheme_update_available) {
      LOG(INFO) << "A newer Wanxiang release is available: "
                << wtou8(result.latest_tag);
    }
    if (result.model_update_available) {
      LOG(INFO) << "A newer Wanxiang grammar model is available: "
                << wtou8(result.latest_model_sha256) << " ("
                << result.latest_model_size << " bytes)";
    }
    return 0;
  }

  if (!wcscmp(L"/?", lpCmdLine) || !wcscmp(L"/help", lpCmdLine)) {
    WCHAR msg[1024] = {0};
    if (LoadString(GetModuleHandle(NULL), IDS_STR_HELP, msg,
                   sizeof(msg) / sizeof(TCHAR))) {
      MessageBox(NULL, msg, L"Weasel Deployer", MB_ICONINFORMATION | MB_OK);
    } else {
      MessageBox(NULL,
                 L"Usage: WeaselSettings.exe [options]\n"
                 L"/acrylic-color - Set Acrylic color scheme\n"
                 L"/acrylic-color-dark - Set dark Acrylic color scheme\n"
                 L"/normal-color - Set normal color scheme\n"
                 L"/normal-color-dark - Set dark normal color scheme\n"
                 L"/? or /help		- Show this help message\n"
                 L"/deploy		- Update Workspace\n"
                 L"/dict		- Manage dictionary\n"
                 L"/sync		- Sync user data\n"
                 L"/install		- Install Weasel (Initial deployment)",
                 L"Weasel Deployer", MB_ICONINFORMATION | MB_OK);
    }
    return 0;
  }

  // Settings must create their frame before Rime reads the user's schemas.
  // ConfigureSettings performs that initialization after the first visible
  // frame, so do not initialize the deployer on this path.
  if (!wcscmp(L"/settings", lpCmdLine))
    return configurator.Run();
  if (!wcscmp(L"/input", lpCmdLine))
    return configurator.Run();
  if (!wcscmp(L"/fonts", lpCmdLine))
    return configurator.ConfigureFonts();
  if (!wcscmp(L"/layout-effects", lpCmdLine))
    return configurator.ConfigureLayoutEffects();
  if (!wcscmp(L"/status-icons", lpCmdLine))
    return configurator.ConfigureStatusIcons();
  if (!lpCmdLine[0])
    return configurator.Run();

  configurator.Initialize();

  if (!wcscmp(L"/acrylic-color", lpCmdLine))
    return configurator.ConfigureColorScheme(
        weasel::ColorSchemeTarget::Acrylic);
  if (!wcscmp(L"/acrylic-color-dark", lpCmdLine))
    return configurator.ConfigureColorScheme(
        weasel::ColorSchemeTarget::AcrylicDark);
  if (!wcscmp(L"/normal-color-dark", lpCmdLine))
    return configurator.ConfigureColorScheme(
        weasel::ColorSchemeTarget::NormalDark);
  if (!wcscmp(L"/normal-color", lpCmdLine))
    return configurator.ConfigureColorScheme(weasel::ColorSchemeTarget::Normal);

  bool deployment_scheduled = !wcscmp(L"/deploy", lpCmdLine);
  if (deployment_scheduled) {
    return configurator.UpdateWorkspace();
  }

  bool dict_management = !wcscmp(L"/dict", lpCmdLine);
  if (dict_management) {
    return configurator.DictManagement();
  }

  bool sync_user_dict = !wcscmp(L"/sync", lpCmdLine);
  if (sync_user_dict) {
    return configurator.SyncUserData();
  }

  return configurator.Run();
}
