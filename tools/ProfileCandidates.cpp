#include <rime_api.h>
#include <cstring>
#include <iostream>
#include <string>
int main(int argc, char** argv) {
  if (argc != 4)
    return 2;
  RimeApi* rime = rime_get_api();
  RIME_STRUCT(RimeTraits, traits);
  traits.shared_data_dir = argv[1];
  traits.prebuilt_data_dir = argv[1];
  traits.user_data_dir = argv[2];
  traits.log_dir = argv[2];
  traits.app_name = "rime.weasel.base-018.test";
  rime->setup(&traits);
  rime->initialize(&traits);
  const auto session = rime->create_session();
  RIME_STRUCT(RimeStatus, status);
  if (!session || !rime->get_status(session, &status) || !status.schema_id ||
      std::strcmp(status.schema_id, "wanxiang")) {
    std::cerr << "Default typing session did not start with Base\n";
    return 7;
  }
  rime->free_status(&status);
  rime->set_option(session, "emoji", false);
  const bool preset = std::string(argv[3]) == "accept";
  if (rime->get_option(session, "emoji"))
    return 9;
  auto lookup = [&](std::string code, std::string word) {
    rime->clear_composition(session);
    for (char key : code)
      rime->process_key(session, key, 0);
    RimeCandidateListIterator it{};
    int pos = 0;
    if (rime->candidate_list_begin(session, &it)) {
      for (int i = 1; i <= 60 && rime->candidate_list_next(&it); ++i) {
        if (word == it.candidate.text) {
          pos = i;
          break;
        }
      }
      rime->candidate_list_end(&it);
    }
    std::cout << code << "=" << pos << " ";
    return pos != 0;
  };
  bool found = lookup("nihao", "你好");
  if (lookup("pingguo", "🍎") != preset || lookup("duihao", "√") != preset ||
      lookup("banquan", "©️") != preset)
    return 11;
  if (preset && !lookup("csdy", "测试短语"))
    return 12;
  std::cout << "PASS emoji off " << argv[3] << "\n";
  rime->destroy_session(session);
  rime->finalize();
  if (!found) {
    std::cerr
        << "Full-pinyin input nihao did not produce the expected candidate\n";
    return 8;
  }
  std::cout
      << "PASS: " << argv[2]
      << " used Base full pinyin and nihao produced the expected candidate\n";
  return 0;
}
