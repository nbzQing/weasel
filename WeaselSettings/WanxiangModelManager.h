#pragma once

#include <atlbase.h>
#include <bits.h>
#include <filesystem>
#include <string>

class WanxiangModelManager {
 public:
  enum class State {
    NotInstalled,
    Installed,
    Modified,
    Downloading,
    WaitingRetry,
    Paused,
    RestartRequired,
    Transferred,
    Error,
  };

  struct Progress {
    State state = State::NotInstalled;
    unsigned long long transferred = 0;
    unsigned long long total = 0;
    HRESULT error_code = S_OK;
    BG_ERROR_CONTEXT error_context = BG_ERROR_CONTEXT_NONE;
    std::wstring error;
  };

  WanxiangModelManager();

  Progress GetProgress();
  unsigned long long InstalledSize() const;
  bool ConfigureTarget(const std::wstring& sha256, unsigned long long size);
  bool Start(std::wstring* error, bool prefer_github = false);
  bool TryGithubFallback(const Progress& progress);
  bool UsingGithub() const { return using_github_; }
  bool Pause(std::wstring* error);
  void Cancel();
  bool CompleteDownload(std::wstring* error);
  bool CompleteAndInstall(std::wstring* error,
                          const std::string& approved_model = {},
                          std::string* unrecognized_model = nullptr,
                          bool only_if_missing = false);
  bool RemoveInstalled(std::wstring* error);
  bool Rollback(std::wstring* error);
  bool Commit(std::wstring* error);
  static bool LoadLastInstalledTime(SYSTEMTIME* local_time);
  static bool HasModelUpdate(const std::wstring& sha256,
                             unsigned long long size);

  static constexpr unsigned long long kExpectedSize = 420343852;
  static constexpr char kGrammarLanguage[] = "wanxiang-lts-zh-hans";
  static constexpr char kExpectedSha256[] =
      "9f80530f470033cfb6d4b44bb861b540f64100426f92dd0f87140883632a3d93";
  static constexpr wchar_t kGithubUrl[] =
      L"https://github.com/amzxyz/rime-wanxiang-data/releases/download/LTS/"
      L"wanxiang-lts-zh-hans.gram";
  static constexpr wchar_t kDownloadUrl[] =
      L"https://cnb.cool/amzxyz/rime-wanxiang/-/releases/download/model/"
      L"wanxiang-lts-zh-hans.gram";

 private:
  bool EnsureManager(std::wstring* error);
  bool AttachExistingJob();
  bool JobCacheMissing() const;
  std::filesystem::path CachePath() const;
  void RecoverInterruptedTransaction();
  State InstalledState();
  std::filesystem::path StagingPath() const;
  std::filesystem::path ModelPath() const;
  std::filesystem::path BackupPath() const;
  std::filesystem::path CommitMarkerPath() const;
  std::wstring GetJobError(HRESULT* error_code,
                           BG_ERROR_CONTEXT* error_context) const;
  bool VerifyStagedFile(std::wstring* error) const;

  std::string target_sha256_ = kExpectedSha256;
  unsigned long long target_size_ = kExpectedSize;
  std::filesystem::file_time_type installed_write_time_{};
  unsigned long long installed_size_ = 0;
  std::string installed_sha256_;
  std::string preserve_backup_sha256_;

  CComPtr<IBackgroundCopyManager> manager_;
  CComPtr<IBackgroundCopyJob> job_;
  std::filesystem::path job_path_;
  bool using_github_ = false;
  bool attempted_fallback_ = false;
  bool ready_to_install_ = false;
  bool installed_this_session_ = false;
  bool backed_up_existing_ = false;
  bool removed_this_session_ = false;
};
