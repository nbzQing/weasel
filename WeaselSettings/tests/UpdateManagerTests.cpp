#include "WanxiangUpdateManager.h"
#include "WanxiangModelManager.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

std::filesystem::path test_user_directory;

namespace {
void Require(bool condition, const char* message) {
  if (!condition)
    throw std::runtime_error(message);
}

std::string Asset(const std::string& algorithm,
                  const std::string& digest,
                  const std::string& size) {
  return "<html>{\"id\":\"model\","
         "\"path\":\"/amzxyz/rime-wanxiang/-/releases/download/model/"
         "wanxiang-lts-zh-hans.gram\","
         "\"name\":\"wanxiang-lts-zh-hans.gram\","
         "\"hashAlgo\":\"" +
         algorithm + "\",\"hashValue\":\"" + digest +
         "\",\"sizeInByte\":" + size + ",\"author\":{}}</html>";
}
}  // namespace

int main(int argc, char** argv) {
  try {
    test_user_directory =
        std::filesystem::temp_directory_path() / "weasel-update-manager-test";
    std::filesystem::create_directories(test_user_directory);
    {
      std::ofstream version(test_user_directory / "version.txt",
                            std::ios::binary | std::ios::trunc);
      version << "17.10.0\n";
    }
    std::wstring tag;
    Require(WanxiangUpdateManager::ParseReleaseAddress(
                L"https://github.com/amzxyz/rime-wanxiang/releases/tag/"
                L"v18.0.0",
                &tag) &&
                tag == L"v18.0.0",
            "GitHub release redirect was not recognized");
    Require(WanxiangUpdateManager::ParseReleaseAddress(
                L"https://cnb.cool/amzxyz/rime-wanxiang/-/releases/tag/"
                L"v17.10.3?tab=assets",
                &tag) &&
                tag == L"v17.10.3",
            "CNB release redirect was not recognized");
    Require(WanxiangUpdateManager::ParseReleaseAddress(
                L"/amzxyz/rime-wanxiang/releases/tag/v18.0.0", &tag) &&
                tag == L"v18.0.0",
            "relative GitHub release redirect was not recognized");
    Require(!WanxiangUpdateManager::ParseReleaseAddress(
                L"https://example.com/releases/tag/v99.0.0", &tag),
            "untrusted release host was accepted");
    Require(!WanxiangUpdateManager::ParseReleaseAddress(
                L"https://github.com/amzxyz/rime-wanxiang/releases/tag/"
                L"dict-nightly",
                &tag),
            "non-version release tag was accepted");
    Require(WanxiangUpdateManager::IsNewerVersion(L"v18.0.0", L"17.10.0"),
            "major version update was not detected");
    Require(WanxiangUpdateManager::IsNewerVersion(L"v17.10.3", L"17.10.0"),
            "patch version update was not detected");
    Require(!WanxiangUpdateManager::IsNewerVersion(L"v17.10.0", L"17.10.0"),
            "equal version was reported as newer");

    const std::string cnb_releases =
        R"([{"tag_name":"v17.10.3","draft":false,"prerelease":false,"assets":[{"name":"rime-wanxiang-lite.zip","hash_algo":"sha256","hash_value":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","size":100}]},{"tag_name":"v99.0.0-beta","draft":false,"prerelease":true,"assets":[{"name":"rime-wanxiang-lite.zip","hash_algo":"sha256","hash_value":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb","size":200}]},{"tag_name":"v18.0.0","draft":false,"prerelease":false,"assets":[{"name":"rime-wanxiang-lite.zip","hash_algo":"sha256","hash_value":"F1C6E330C822B667F39D0EE596FA6069550BD2FAC7E6CB5E227510C0A25314C3","size":32212731}]}])";
    WanxiangUpdateManager::SchemeRelease scheme_release;
    Require(WanxiangUpdateManager::ParseCnbSchemeReleases(cnb_releases,
                                                          &scheme_release),
            "valid CNB release list was rejected");
    Require(scheme_release.tag == L"v18.0.0" && scheme_release.from_cnb &&
                scheme_release.size == 32212731 &&
                scheme_release.sha256 ==
                    L"f1c6e330c822b667f39d0ee596fa6069550bd2fac7e6cb5e227510c0a"
                    L"25314c3",
            "CNB parser did not select the highest stable verified release");
    const std::string github_releases =
        R"([{"tag_name":"v18.0.0","draft":false,"prerelease":false,"assets":[{"name":"rime-wanxiang-lite.zip","digest":"sha256:e530647357b02dcc84b8b1e0ae7c12c792a4f55f4c7b28f8a5c1aa981d999709","size":32212622}]}])";
    Require(WanxiangUpdateManager::ParseGithubSchemeReleases(github_releases,
                                                             &scheme_release) &&
                !scheme_release.from_cnb && scheme_release.tag == L"v18.0.0",
            "valid GitHub fallback metadata was rejected");
    using Edition = WanxiangUpdateManager::SchemeEdition;
    Require(!WanxiangUpdateManager::ParseGithubSchemeReleases(
                github_releases, &scheme_release, Edition::Base),
            "the Base query accepted a Lite asset");
    auto base_releases = github_releases;
    base_releases.replace(base_releases.find("rime-wanxiang-lite.zip"),
                          std::string("rime-wanxiang-lite.zip").size(),
                          "rime-wanxiang-base.zip");
    Require(WanxiangUpdateManager::ParseGithubSchemeReleases(
                base_releases, &scheme_release, Edition::Base) &&
                scheme_release.edition == Edition::Base &&
                scheme_release.url.find(L"rime-wanxiang-base.zip") !=
                    std::wstring::npos,
            "the Base release could not be selected");

    WanxiangUpdateManager::SaveLastRelease(L"v18.0.0");
    WanxiangUpdateManager::Result cached;
    Require(WanxiangUpdateManager::LoadCachedResult(&cached),
            "scheme cache depended on model metadata");
    Require(cached.scheme_update_available && cached.update_available &&
                !cached.model_update_available,
            "cached scheme update was discarded without model metadata");

    const std::string known_digest(WanxiangModelManager::kExpectedSha256);
    WanxiangUpdateManager::ModelRelease known_model;
    known_model.sha256.assign(known_digest.begin(), known_digest.end());
    known_model.size = WanxiangModelManager::kExpectedSize;
    WanxiangUpdateManager::SaveLastModel(known_model);
    const auto model_path = test_user_directory / L"wanxiang-lts-zh-hans.gram";
    const auto write_model = [&](char value) {
      std::ofstream file(model_path, std::ios::binary | std::ios::trunc);
      const std::string bytes(known_model.size, value);
      file.write(bytes.data(), bytes.size());
    };
    write_model('Z');
    Require(WanxiangUpdateManager::LoadCachedResult(&cached) &&
                !cached.model_update_available,
            "the cached check reported an update for the exact manual model");
    write_model('X');
    Require(WanxiangUpdateManager::LoadCachedResult(&cached) &&
                cached.model_update_available,
            "the cached check trusted a stale record for a same-size file");
    const auto base_schema = test_user_directory / L"wanxiang.schema.yaml";
    std::ofstream(base_schema) << "schema: {schema_id: wanxiang}\n";
    Require(WanxiangUpdateManager::LoadBaseSchemeVersion() == L"17.10.0" &&
                WanxiangUpdateManager::LoadInstalledSchemeVersion() ==
                    WanxiangUpdateManager::kInstalledVersion,
            "the Base version was not attributed to the correct edition");
    Require(WanxiangUpdateManager::LoadCachedResult(&cached) &&
                !cached.scheme_update_available &&
                cached.model_update_available,
            "Base-only installation received a Lite update or lost its model "
            "update");
    WanxiangUpdateManager::SaveLastRelease(L"v18.0.0", Edition::Base);
    WanxiangUpdateManager::SaveLastModel(known_model);
    Require(WanxiangUpdateManager::LoadCachedResult(&cached) &&
                cached.scheme_update_available &&
                cached.edition == Edition::Base &&
                cached.model_update_available,
            "the Base update and grammar model were not both retained");
    std::filesystem::remove(base_schema);
    std::filesystem::remove(model_path);

    const std::string uppercase_digest(64, 'A');
    WanxiangUpdateManager::ModelRelease release;
    Require(WanxiangUpdateManager::ParseModelRelease(
                Asset("sha256", uppercase_digest, "420343852"), &release),
            "valid CNB model metadata was rejected");
    Require(release.sha256 == std::wstring(64, L'a'),
            "model checksum was not normalized");
    Require(release.size == 420343852, "model size was not parsed exactly");
    WanxiangUpdateManager::SaveLastModel(release);
    WanxiangUpdateManager::SaveLastRelease(L"v18.0.1");
    std::wstring stale_sha256;
    unsigned long long stale_size = 0;
    Require(!WanxiangUpdateManager::LoadLastModelMetadata(&stale_sha256,
                                                          &stale_size),
            "a fresh scheme check retained stale model metadata");
    Require(!WanxiangUpdateManager::ParseModelRelease(
                Asset("md5", uppercase_digest, "420343852"), &release),
            "non-SHA256 metadata was accepted");
    Require(!WanxiangUpdateManager::ParseModelRelease(
                Asset("sha256", std::string(63, 'a'), "420343852"), &release),
            "short checksum was accepted");
    Require(!WanxiangUpdateManager::ParseModelRelease(
                Asset("sha256", uppercase_digest, "0"), &release),
            "zero-sized model was accepted");
    auto wrong_path = Asset("sha256", uppercase_digest, "420343852");
    const std::string expected_name = "wanxiang-lts-zh-hans.gram";
    const auto name = wrong_path.find(expected_name);
    wrong_path.replace(name, expected_name.size(), "untrusted-model-file.gram");
    Require(!WanxiangUpdateManager::ParseModelRelease(wrong_path, &release),
            "unexpected model path was accepted");
    const auto github_model = [](std::string tag, std::string digest) {
      return R"({"tag_name":")" + tag +
             R"(","assets":[{"name":"wanxiang-lts-zh-hans.dlm","size":12},)"
             R"({"name":"wanxiang-lts-zh-hans.gram","size":383997996,)"
             R"("digest":"sha256:)" +
             digest + R"("}]})";
    };
    const std::string sha(64, 'b');
    Require(WanxiangUpdateManager::ParseGithubModelRelease(
                github_model("LTS", sha), &release) &&
                release.from_github && release.size == 383997996 &&
                release.sha256 == std::wstring(64, L'b'),
            "GitHub model not identified");
    Require(!WanxiangUpdateManager::ParseGithubModelRelease(
                github_model("latest", sha), &release) &&
                !WanxiangUpdateManager::ParseGithubModelRelease(
                    github_model("LTS", "invalid"), &release),
            "wrong tag or invalid GitHub checksum accepted");
    if (argc > 1 && std::string(argv[1]) == "--network") {
      const auto result = WanxiangUpdateManager::CheckNow();
      Require(result.success, "live release check failed");
      Require(
          result.latest_model_size && result.latest_model_sha256.size() == 64,
          "live model metadata was incomplete");
      Require(result.latest_scheme_from_cnb,
              "live release check did not prefer CNB");
      Require(!result.latest_scheme_url.empty() &&
                  result.latest_scheme_size != 0 &&
                  result.latest_scheme_sha256.size() == 64,
              "live scheme metadata was incomplete");
      Require(!WanxiangUpdateManager::IsNewerVersion(
                  WanxiangUpdateManager::kInstalledVersion, result.latest_tag),
              "live release check returned an older stable version");
      std::wcout << L"Live release check found " << result.latest_tag << L'\n';
    }
    std::cout << "Update manager tests passed\n";
    std::filesystem::remove_all(test_user_directory);
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
  return 0;
}
