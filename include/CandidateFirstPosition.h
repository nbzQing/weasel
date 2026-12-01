#pragma once

#include <windows.h>
#include <optional>

namespace weasel {
inline bool IsCaretExtent(const RECT& rc) {
  return rc.left == rc.right && rc.top < rc.bottom &&
         (rc.left != 0 || rc.top != 0);
}

inline bool HasHorizontalCaretConflict(const RECT& insertion,
                                       const RECT& composition) {
  return IsCaretExtent(insertion) && IsCaretExtent(composition) &&
         insertion.top == composition.top &&
         insertion.bottom == composition.bottom &&
         insertion.left != composition.left;
}

struct CandidateFirstPosition {
  std::optional<RECT> rect;
  bool waitingForLayout = false;

  void Update(const RECT& position, bool conflict) {
    if (waitingForLayout && rect && EqualRect(&*rect, &position))
      return;
    const bool defer = !waitingForLayout && !rect && conflict;
    rect = position;
    waitingForLayout = defer;
  }
};
}  // namespace weasel
