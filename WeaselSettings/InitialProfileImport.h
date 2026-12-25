#pragma once

#include <windows.h>

#include <array>
#include <filesystem>

namespace initial_profile {

inline constexpr std::array kFiles{L"personal.dict.yaml",
                                   L"wanxiang.custom.yaml",
                                   L"wanxiang_custom.dict.yaml",
                                   L"wanxiang_phrase.custom.yaml",
                                   L"wanxiang_reverse.custom.yaml",
                                   L"weasel.custom.yaml",
                                   L"my_dicts\\other_emoji.dict.yaml",
                                   L"direct_emoji.dict.yaml",
                                   L"direct_emoji.schema.yaml",
                                   L"lua\\direct_emoji.lua"};

inline bool IsEmptyProfile(const std::filesystem::path& path) {
  std::error_code ec;
  return std::filesystem::is_directory(path, ec) && !ec &&
         std::filesystem::is_empty(path, ec) && !ec;
}

inline bool CanOffer(const std::filesystem::path& source,
                     const std::filesystem::path& destination) {
  std::error_code error;
  if (!IsEmptyProfile(destination))
    return false;
  for (const auto* file : kFiles) {
    if (!std::filesystem::is_regular_file(source / file, error) || error)
      return false;
  }
  return true;
}

enum class ImportResult { Skipped, Imported, RolledBack, CleanupFailed };

inline ImportResult Import(const std::filesystem::path& source,
                           const std::filesystem::path& destination) {
  // Check again after the dialog in case another program created a profile.
  if (!CanOffer(source, destination))
    return ImportResult::Skipped;
  const auto dictionaries = destination / L"my_dicts";
  if (!::CreateDirectoryW(dictionaries.c_str(), nullptr))
    return ImportResult::RolledBack;

  const auto lua = destination / L"lua";
  if (!::CreateDirectoryW(lua.c_str(), nullptr)) {
    return ::RemoveDirectoryW(dictionaries.c_str())
               ? ImportResult::RolledBack
               : ImportResult::CleanupFailed;
  }

  size_t copied = 0;
  for (const auto* file : kFiles) {
    // CopyFileW with fail-if-exists also protects against a late collision.
    if (!::CopyFileW((source / file).c_str(), (destination / file).c_str(),
                     TRUE)) {
      bool cleaned = true;
      while (copied > 0) {
        const auto created = destination / kFiles[--copied];
        if (!::DeleteFileW(created.c_str()) &&
            ::GetLastError() != ERROR_FILE_NOT_FOUND)
          cleaned = false;
      }
      if (!::RemoveDirectoryW(lua.c_str()))
        cleaned = false;
      if (!::RemoveDirectoryW(dictionaries.c_str()))
        cleaned = false;
      return cleaned ? ImportResult::RolledBack : ImportResult::CleanupFailed;
    }
    ++copied;
  }
  return ImportResult::Imported;
}

}  // namespace initial_profile
