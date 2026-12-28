#pragma once

#include "WanxiangModelManager.h"
#include <memory>

namespace initial_model {
inline bool ShouldOffer(bool fresh_base,
                        bool interactive,
                        bool preview,
                        bool missing) {
  return fresh_base && interactive && !preview && missing;
}

std::unique_ptr<WanxiangModelManager> Offer(HWND owner,
                                            bool fresh_base,
                                            bool interactive,
                                            bool preview);
void Finish(HWND owner, WanxiangModelManager& manager, bool deployed);
}  // namespace initial_model
