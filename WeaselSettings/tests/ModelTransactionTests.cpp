#include "WanxiangModelManager.h"
#include "InitialModelSetup.h"

#include <fstream>
#include <iostream>
#include <stdexcept>

std::filesystem::path test_user_directory;

namespace {
void Require(bool condition, const char* message) {
  if (!condition)
    throw std::runtime_error(message);
}

void Write(const std::filesystem::path& path, char value) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream output(path, std::ios::binary);
  const std::string bytes(WanxiangModelManager::kExpectedSize, value);
  output.write(bytes.data(), bytes.size());
  Require(output.good(), "fixture write failed");
}

char FirstByte(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  char byte = 0;
  input.get(byte);
  Require(input.good(), "installed file read failed");
  return byte;
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (argc != 3)
    return 2;
  ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  try {
    const std::filesystem::path root(argv[1]);
    test_user_directory = root / L"user";
    const auto staging = std::filesystem::path(argv[2]) / L"model.part";
    const auto model = test_user_directory / L"wanxiang-lts-zh-hans.gram";
    constexpr wchar_t previous_sha256[] =
        L"6896d9ea3f73a4434f5832bc65714e7d066f177373f36f34dc8a6f735daa41b1";
    std::wstring error;

    Require(initial_model::ShouldOffer(true, true, false, true),
            "missing model was not offered on a fresh install");
    Require(!initial_model::ShouldOffer(false, true, false, true) &&
                !initial_model::ShouldOffer(true, false, false, true) &&
                !initial_model::ShouldOffer(true, true, true, true) &&
                !initial_model::ShouldOffer(true, true, false, false),
            "upgrade, silent, preview or existing model triggered a prompt");
    {
      WanxiangModelManager manager;
      manager.job_path_ = staging;
      Write(staging, 'Z');
      Require(manager.CompleteAndInstall(&error, {}, nullptr, true),
              "fresh optional model failed");
      Require(manager.Rollback(&error) && !std::filesystem::exists(model) &&
                  std::filesystem::exists(staging),
              "failed deployment lost the cache or left the model installed");
      Write(model, 'A');
      Require(!manager.CompleteAndInstall(&error, {}, nullptr, true) &&
                  FirstByte(model) == 'A',
              "installer replaced a model added during download");
      std::filesystem::remove(model);
    }

    // Exercise the production install/commit implementation with a small,
    // pinned fixture; only artifact constants and external IPC are substituted.
    {
      WanxiangModelManager manager;
      Require(manager.CachePath().wstring().find(
                  test_user_directory.wstring()) == std::wstring::npos,
              "download cache must be independent of the Rime user directory");
      Write(staging, 'Z');
      manager.job_path_ = staging;
      Require(manager.CompleteDownload(&error),
              "completed download could not be verified");
      Require(!std::filesystem::exists(model),
              "completing a download installed the model early");
      Require(manager.GetProgress().state ==
                  WanxiangModelManager::State::Transferred,
              "verified download was not reported as ready to install");
      Require(manager.CompleteAndInstall(&error), "fresh model install failed");
      Require(FirstByte(model) == 'Z', "wrong installed content");
      Require(manager.Commit(&error), "model commit failed");
      Require(!std::filesystem::exists(staging),
              "committed cache was not cleaned");
      Require(!std::filesystem::exists(manager.BackupPath()), "backup leaked");
    }
    {
      WanxiangModelManager manager;
      Write(model, 'A');
      Require(
          manager.GetProgress().state == WanxiangModelManager::State::Modified,
          "an unrelated model of the same size was treated as current");
      Require(!WanxiangModelManager::HasModelUpdate(
                  previous_sha256, WanxiangModelManager::kExpectedSize),
              "a manually installed current model was not recognized");
      Require(WanxiangModelManager::HasModelUpdate(
                  std::wstring(64, L'a'), WanxiangModelManager::kExpectedSize),
              "an update with the same size as the current model was ignored");
      Write(staging, 'Z');
      manager.job_path_ = staging;
      manager.ready_to_install_ = true;
      Require(manager.CompleteAndInstall(&error), "replacement failed");
      Require(manager.Rollback(&error), "deployment rollback failed");
      Require(FirstByte(model) == 'A', "rollback lost the original model");
      Require(std::filesystem::exists(staging),
              "rollback discarded retry cache");
      Require(manager.GetProgress().state ==
                  WanxiangModelManager::State::Transferred,
              "rollback did not preserve a reusable verified download");
    }
    {
      WanxiangModelManager manager;
      Write(staging, 'X');
      manager.job_path_ = staging;
      manager.ready_to_install_ = true;
      Require(!manager.CompleteAndInstall(&error),
              "corrupt cache was installed");
      Require(FirstByte(model) == 'A',
              "checksum failure changed original model");
    }
    {
      WanxiangModelManager manager;
      Write(staging, 'Z');
      std::ofstream(model, std::ios::binary) << "custom model";
      manager.job_path_ = staging;
      manager.ready_to_install_ = true;
      std::string unrecognized_model;
      Require(!manager.CompleteAndInstall(&error, {}, &unrecognized_model) &&
                  !unrecognized_model.empty(),
              "unrecognized model did not require approval");
      Require(FirstByte(model) == 'c', "custom model content changed");
      Require(std::filesystem::exists(staging),
              "cache lost after install failure");
      std::ofstream(model, std::ios::binary) << "another custom model";
      std::string changed_model;
      Require(!manager.CompleteAndInstall(&error, unrecognized_model,
                                          &changed_model) &&
                  !changed_model.empty() &&
                  changed_model != unrecognized_model &&
                  FirstByte(model) == 'a',
              "approval was reused for a different model");
      Require(manager.CompleteAndInstall(&error, changed_model),
              "approved model replacement failed");
      Require(manager.Rollback(&error) && FirstByte(model) == 'a',
              "deployment rollback lost the manually installed model");
      Require(manager.CompleteAndInstall(&error, changed_model) &&
                  manager.Commit(&error) && FirstByte(model) == 'Z',
              "approved model update failed to commit");
      const auto saved =
          manager.BackupPath().parent_path() /
          ("wanxiang-lts-zh-hans-" + changed_model + ".gram.backup");
      Require(FirstByte(saved) == 'a' &&
                  !std::filesystem::exists(manager.BackupPath()),
              "confirmed update did not leave a retained backup");

      std::filesystem::remove(model);
      Write(staging, 'Z');
      manager.job_path_ = staging;
      Require(manager.Start(&error), "verified cache retry failed");
      Require(!manager.job_, "cache retry started another download");
      Require(manager.CompleteAndInstall(&error), "cache reinstall failed");
      Require(manager.Commit(&error), "cache reinstall commit failed");
    }
    {
      WanxiangModelManager manager;
      Write(manager.BackupPath(), 'A');
      std::ofstream marker(manager.CommitMarkerPath(), std::ios::binary);
      const std::wstring digest(previous_sha256);
      marker << "preserve " << std::string(digest.begin(), digest.end())
             << '\n';
      marker.close();
      WanxiangModelManager recovered;
      const auto saved = recovered.BackupPath().parent_path() /
                         (L"wanxiang-lts-zh-hans-" + digest + L".gram.backup");
      Require(FirstByte(saved) == 'A' && FirstByte(model) == 'Z' &&
                  !std::filesystem::exists(recovered.CommitMarkerPath()) &&
                  !std::filesystem::exists(recovered.BackupPath()),
              "interrupted commit did not preserve the previous model");
    }
    {
      const auto legacy_cache = test_user_directory / L".weasel-packages" /
                                L"wanxiang-lts-zh-hans.gram.part";
      {
        WanxiangModelManager manager;
        Write(legacy_cache, 'Z');
        manager.job_path_ = legacy_cache;
        manager.ready_to_install_ = true;
        Require(manager.CompleteAndInstall(&error),
                "cleanup fixture install failed");
        HANDLE lock = ::CreateFileW(legacy_cache.c_str(), GENERIC_READ,
                                    FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
        Require(lock != INVALID_HANDLE_VALUE, "cache lock failed");
        const bool committed = manager.Commit(&error);
        ::CloseHandle(lock);
        Require(committed, "cleanup failure reversed successful deployment");
        Require(std::filesystem::exists(legacy_cache),
                "locked cache disappeared");
      }
      WanxiangModelManager manager;
      Require(!std::filesystem::exists(legacy_cache),
              "pending cleanup did not retry");
      Require(FirstByte(model) == 'Z', "cache cleanup changed installed model");
    }
    {
      WanxiangModelManager manager;
      Require(manager.RemoveInstalled(&error), "remove model failed");
      // Simulate process exit after replacement but before transaction commit.
      Write(model, 'X');
    }
    {
      WanxiangModelManager manager;
      Require(FirstByte(model) == 'Z',
              "interrupted transaction recovery failed");
    }
    {
      WanxiangModelManager manager;
      Require(manager.RemoveInstalled(&error), "committed remove failed");
      Require(manager.Commit(&error), "remove commit failed");
      Require(!std::filesystem::exists(model),
              "committed removal left the model installed");
      Require(manager.GetProgress().state ==
                  WanxiangModelManager::State::NotInstalled,
              "committed removal kept an installed model state");
    }
    std::cout << "Model transaction tests passed\n";
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
  ::CoUninitialize();
  return 0;
}
