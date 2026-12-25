#pragma once

#include <windows.h>
#include <cstdint>
#include <memory>

namespace weasel {

// The panel owns the upper composition target and all positioning. This
// object owns only the material behind the transparent swap chain.
class AcrylicBackdrop {
 public:
  AcrylicBackdrop();
  ~AcrylicBackdrop();
  void Attach(HWND window) noexcept;
  void Detach() noexcept;
  uint32_t Update(const RECT* content, int radius, uint32_t color) noexcept;

 private:
  struct Resources;
  std::unique_ptr<Resources> resources_;
};

}  // namespace weasel
