#pragma once

#include <windows.h>

#include <memory>

namespace weasel {

class NativeCandidateAcrylic {
 public:
  static std::unique_ptr<NativeCandidateAcrylic> Prepare(float blur) noexcept;
  ~NativeCandidateAcrylic();

  bool Attach(HWND hwnd, float blur) noexcept;
  void UpdateBlur(float blur) noexcept;
  void Detach() noexcept;
  bool Present(const void* pixels,
               int width,
               int height,
               const RECT& content,
               int radius) noexcept;

 private:
  struct Resources;
  explicit NativeCandidateAcrylic(std::unique_ptr<Resources> resources);
  std::unique_ptr<Resources> resources_;
};

}  // namespace weasel
