// Unit tests for SlotStack (lang/c/vm/vm.h) - the inline-capacity operand
// stack that replaced std::vector<Slot> for frames. The container contract
// (contiguous storage for SlotArgsView, reference stability across PopBack,
// move-only frame reuse, refcount-correct destroy/move on every modifier)
// is pinned here; .al tests only observe it indirectly through every
// instruction the interpreter executes.
//
// Heavy UT (needs_lang_obj): destroying object slots goes through the
// GcUnref inline chain, which references gc.cc/vm.cc symbols (same build
// contract as tests/ut/recursive_addsub).

#include "vm/vm.h"

#include <cassert>
#include <cstdio>

using namespace lang;
using lang::vm::GcCollector;
using lang::vm::GcNew;
using lang::vm::GcRef;
using lang::vm::GcString;
using lang::vm::GcUnref;
using lang::vm::Slot;
using lang::vm::SlotStack;

namespace {

int Refcount(const void *gcObj) {
  auto *h = reinterpret_cast<const lang::vm::GcHeader *>(gcObj);
  return h->refcount.load(std::memory_order_relaxed);
}

void TestBasicsAndInlineCapacity() {
  SlotStack st;
  assert(st.Empty() && st.Size() == 0);
  assert(st.begin() == st.end());

  // 8 elements fit the inline buffer without any growth.
  for (int i = 0; i < 8; ++i) {
    st.PushBack(Slot::Int(i));
  }
  assert(st.Size() == 8);
  assert(st.Capacity() == 8);  // no heap buffer allocated

  // The 9th push doubles capacity and preserves contents.
  st.PushBack(Slot::Int(8));
  assert(st.Size() == 9);
  assert(st.Capacity() == 16);
  for (int i = 0; i < 9; ++i) {
    if (st[static_cast<size_t>(i)].GetInt() != i) {
      fprintf(stderr, "FAIL: growth lost element %d\n", i);
      assert(false);
    }
  }

  // PopBack returns to 8 live elements (buffer retained).
  st.PopBack();
  assert(st.Size() == 8 && st.Capacity() == 16);
  assert(st.Back().GetInt() == 7);

  // EmplaceBack constructs in place.
  Slot &emplaced = st.EmplaceBack(Slot::Int(100));
  assert(emplaced.GetInt() == 100 && st.Size() == 9);
  printf("PASS: slot stack basics and inline capacity\n");
}

void TestGrowthPreservesContents() {
  SlotStack st;
  const int kCount = 100;
  for (int i = 0; i < kCount; ++i) {
    st.PushBack(Slot::Int(i * 3));
  }
  assert(st.Size() == static_cast<size_t>(kCount));
  for (int i = 0; i < kCount; ++i) {
    assert(st[static_cast<size_t>(i)].GetInt() == i * 3);
  }
  // Reverse-iterator access used by the call-argument paths: *(rbegin()+N)
  // addresses stack[size-1-N].
  assert((*st.rbegin()).GetInt() == (kCount - 1) * 3);
  assert((*(st.rbegin() + 2)).GetInt() == (kCount - 3) * 3);
  // Contiguous storage: Data() pointer arithmetic matches operator[].
  assert(st.Data()[5].GetInt() == 15);
  assert(st.Data() + st.Size() == st.end());
  printf("PASS: slot stack growth preserves contents\n");
}

void TestObjectSlotRefcounts() {
  auto &gc = GcCollector::instance();
  size_t liveBefore = gc.LiveObjectCount();

  auto *gs = GcNew<GcString>("stack");
  GcRef(&gs->header);  // external anchor so raw refcounts stay observable
  assert(Refcount(gs) == 1);
  {
    SlotStack st;
    st.PushBack(Slot::String(gs));  // +1
    st.PushBack(Slot::String(gs));  // +1
    st.PushBack(Slot::Int(7));      // storeless
    assert(st.Size() == 3 && Refcount(gs) == 3);

    st.PopBack();  // storeless pop: no ref change
    assert(Refcount(gs) == 3);
    st.PopBack();  // object pop: -1
    assert(Refcount(gs) == 2 && st.Size() == 1);

    // Insert at begin: shifts the object (move, net zero) and adds a ref.
    st.Insert(st.begin(), Slot::String(gs));  // +1
    assert(Refcount(gs) == 3 && st.Size() == 2);
    assert(st[0].GetString() == gs && st[1].GetString() == gs);

    // Range erase: only the erased elements release.
    st.Erase(st.begin(), st.begin() + 2);  // -2
    assert(Refcount(gs) == 1 && st.Size() == 0);

    // Reinsert then Clear releases everything at once.
    st.PushBack(Slot::String(gs));
    st.PushBack(Slot::String(gs));
    st.Clear();  // -2
    assert(Refcount(gs) == 1 && st.Size() == 0 && st.Empty());
  }  // empty dtor: nothing further to release
  assert(Refcount(gs) == 1);
  GcUnref(&gs->header);  // release the anchor; the object frees
  assert(gc.LiveObjectCount() == liveBefore);
  printf("PASS: slot stack object refcounts\n");
}

void TestInsertAndErase() {
  SlotStack st;
  for (int i = 0; i < 6; ++i) {
    st.PushBack(Slot::Int(i));
  }

  // Insert in the middle without reallocation.
  st.Insert(st.begin() + 2, Slot::Int(99));
  assert(st.Size() == 7);
  const int expect1[] = {0, 1, 99, 2, 3, 4, 5};
  for (size_t i = 0; i < 7; ++i) {
    assert(st[i].GetInt() == expect1[i]);
  }

  // Insert at the end.
  st.Insert(st.end(), Slot::Int(77));
  assert(st.Back().GetInt() == 77 && st.Size() == 8);

  // Insert at the front forces the shift-up path at full capacity.
  st.Insert(st.begin(), Slot::Int(-1));
  assert(st.Size() == 9 && st[0].GetInt() == -1 && st[1].GetInt() == 0);

  // Single-position erase.
  st.Erase(st.begin() + 3);  // removes 99
  assert(st[3].GetInt() == 2);

  // Erase a tail range.
  st.Erase(st.begin() + 5, st.end());
  assert(st.Size() == 5);
  assert(st[4].GetInt() == 3);
  printf("PASS: slot stack insert/erase\n");
}

void TestResize() {
  auto &gc = GcCollector::instance();
  size_t liveBefore = gc.LiveObjectCount();

  auto *gs = GcNew<GcString>("resize");
  GcRef(&gs->header);
  {
    SlotStack st;
    for (int i = 0; i < 5; ++i) {
      st.PushBack(Slot::String(gs));
    }
    st.PushBack(Slot::Int(1));
    assert(Refcount(gs) == 6);

    // Truncate: destroyed tail releases its refs.
    st.Resize(3);
    assert(st.Size() == 3 && Refcount(gs) == 4);

    // Extend: new elements are default (invalid) slots.
    st.Resize(6);
    assert(st.Size() == 6 && Refcount(gs) == 4);
    for (size_t i = 3; i < 6; ++i) {
      assert(st[i].IsInvalid());
    }
  }  // stack destroyed: its 3 remaining refs release
  assert(Refcount(gs) == 1);
  GcUnref(&gs->header);  // release the anchor; the object frees
  assert(gc.LiveObjectCount() == liveBefore);
  printf("PASS: slot stack resize\n");
}

void TestClearKeepsCapacity() {
  SlotStack st;
  for (int i = 0; i < 40; ++i) {
    st.PushBack(Slot::Int(i));
  }
  size_t cap = st.Capacity();
  assert(cap >= 64);
  st.Clear();
  assert(st.Empty() && st.Size() == 0);
  assert(st.Capacity() == cap);  // buffer kept for the next frame reuse
  st.PushBack(Slot::Int(5));
  assert(st[0].GetInt() == 5);
  printf("PASS: slot stack clear keeps capacity\n");
}

void TestMoveSemantics() {
  // Heap-buffer move: ownership transfer of the allocation.
  SlotStack a;
  for (int i = 0; i < 20; ++i) {
    a.PushBack(Slot::Int(i));
  }
  assert(a.Capacity() >= 32);
  SlotStack b = std::move(a);
  assert(b.Size() == 20);
  assert(a.Size() == 0 && a.Empty());  // moved-from resets to the inline buffer
  for (int i = 0; i < 20; ++i) {
    assert(b[static_cast<size_t>(i)].GetInt() == i);
  }

  // Inline-buffer move: elements are moved one by one.
  SlotStack c;
  for (int i = 0; i < 5; ++i) {
    c.PushBack(Slot::Int(i + 100));
  }
  SlotStack d = std::move(c);
  assert(d.Size() == 5 && d[4].GetInt() == 104);
  assert(c.Size() == 0);

  // Move-assign: the target releases its old contents first.
  auto *gs = GcNew<GcString>("move");
  GcRef(&gs->header);
  {
    SlotStack holder;
    holder.PushBack(Slot::String(gs));  // ref held by holder
    assert(Refcount(gs) == 2);
    holder = std::move(d);  // releases the old object ref
    assert(Refcount(gs) == 1);
    assert(holder.Size() == 5 && holder[0].GetInt() == 100);
    assert(d.Size() == 0);
  }
  assert(Refcount(gs) == 1);
  GcUnref(&gs->header);
  printf("PASS: slot stack move semantics\n");
}

void TestReferenceStabilityAcrossPopBack() {
  SlotStack st;
  for (int i = 0; i < 10; ++i) {
    st.PushBack(Slot::Int(i));
  }
  Slot *ref = &st[3];
  for (int i = 0; i < 4; ++i) {
    st.PopBack();  // pops indices 9..6; index 3 must stay untouched
  }
  assert(ref->GetInt() == 3);
  assert(st.Size() == 6);
  printf("PASS: slot stack reference stability across pop\n");
}

void TestSelfMoveAssignIsNoOp() {
  SlotStack st;
  for (int i = 0; i < 12; ++i) {
    st.PushBack(Slot::Int(i));
  }
  SlotStack &alias = st;
  st = std::move(alias);  // NOLINT: pins the this==&other guard
  assert(st.Size() == 12);
  assert(st[0].GetInt() == 0 && st[11].GetInt() == 11);
  printf("PASS: slot stack self move-assign guard\n");
}

}  // namespace

int main() {
  GcCollector::instance().SetThreshold(1 << 30);

  TestBasicsAndInlineCapacity();
  TestGrowthPreservesContents();
  TestObjectSlotRefcounts();
  TestInsertAndErase();
  TestResize();
  TestClearKeepsCapacity();
  TestMoveSemantics();
  TestReferenceStabilityAcrossPopBack();
  TestSelfMoveAssignIsNoOp();
  printf("All slot stack tests passed.\n");
  return 0;
}
