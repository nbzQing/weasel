#pragma once

class UIStyleSettings;
namespace weasel {
enum class ColorSchemeTarget;
}
namespace settings_navigation {
enum class Page;
}

class Configurator {
 public:
  explicit Configurator();

  void Initialize(bool create_placeholders = true);
  int Run();
  int ConfigureColorScheme(weasel::ColorSchemeTarget target);
  int ConfigureFonts();
  int ConfigureLayoutEffects();
  int ConfigureStatusIcons();
  int UpdateWorkspace(bool report_errors = false,
                      bool install_bundled_scheme = false);
  int DictManagement();
  int SyncUserData();

 private:
  int ConfigureSettings(settings_navigation::Page initial_page);
};
