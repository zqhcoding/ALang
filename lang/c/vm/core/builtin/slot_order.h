// Shared cross-type ordering for list sort(), sorted() and the mixed
// min/max family: int < float < string < bool by type rank first, then
// same-type value comparison. One comparator so a mixed-list sorted() and
// the in-place list.sort() agree rank-for-rank (they previously disagreed:
// sorted() fell back to a ToString string compare for non-numeric types).
#ifndef AL_VM_SLOT_ORDER_H_
#define AL_VM_SLOT_ORDER_H_

#include "vm/slot.h"

namespace lang {
namespace vm {

inline int SlotSortTypeRank(SlotType t) {
  switch (t) {
    case SlotInt:
      return 0;
    case SlotFloat:
      return 1;
    case SlotString:
      return 2;
    case SlotBool:
      return 3;
    default:
      return 4;
  }
}

inline bool SlotSortLess(const Slot &a, const Slot &b) {
  const int ra = SlotSortTypeRank(a.Type());
  const int rb = SlotSortTypeRank(b.Type());
  if (ra != rb) {
    return ra < rb;
  }
  switch (a.Type()) {
    case SlotInt:
      return a.GetInt() < b.GetInt();
    case SlotFloat:
      return a.GetFloat() < b.GetFloat();
    case SlotString:
      return a.GetString()->data < b.GetString()->data;
    case SlotBool:
      return !a.GetBool() && b.GetBool();  // false < true
    default:
      return a.GetPtr() < b.GetPtr();
  }
}

}  // namespace vm
}  // namespace lang

#endif  // AL_VM_SLOT_ORDER_H_
