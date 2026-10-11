// Unit tests for the VM's open-addressing hash containers: FlatHashMap /
// FlatHashSet / StringInternTable (lang/c/vm/flat_hash_map.h) and
// OrderedHashMap (lang/c/vm/ordered_hash_map.h). These are pure data
// structures with no VM dependency, so the UT links light (same build
// contract as tests/ut/lexer).
//
// They back object attribute tables, set membership and the name-interning
// registry. The deletion algorithms are the delicate part that end-to-end
// tests only exercise accidentally, so they are pinned here directly:
//   - FlatHashMap/FlatHashSet ShiftBack probe-sequence repair (including the
//     cyclic wraparound branch), forced via an all-collide hash functor.
//   - OrderedHashMap tombstone handling + Rebuild compaction preserving the
//     relative insertion order of live entries (Python 3.7+ dict semantics).
//
// Note: FlatHashMap::Reserve currently rounds to n*2 instead of the next
// power of two (a registered issue); functional consistency still holds, so
// the Reserve assertions below pin find/insert behavior, not the capacity
// power-of-two invariant.

#include "vm/flat_hash_map.h"
#include "vm/ordered_hash_map.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <unordered_set>
#include <vector>

using lang::vm::FlatHashMap;
using lang::vm::FlatHashSet;
using lang::vm::OrderedHashMap;
using lang::vm::StringInternTable;
using lang::vm::Uint32Equal;
using lang::vm::Uint32FlatMap;
using lang::vm::Uint32Hash;
using lang::vm::Uint64FlatMap;
using lang::vm::Uint64FlatSet;
using lang::vm::Uint64Hash;

namespace {

// All keys collide on one home slot: forces maximal probe chains and makes
// ShiftBack's repair logic observable.
struct FixedHash0 {
  size_t operator()(uint32_t) const noexcept { return 0; }
};

// All keys collide on the last slot: exercises the wraparound branch of
// ShiftBack (probe sequence crosses the end of the bucket array).
struct FixedHashLast {
  size_t operator()(uint32_t) const noexcept { return 0xFFFFFFFF; }
};

void TestFlatHashMapBasics() {
  Uint32FlatMap<int> m;
  assert(m.Empty());
  assert(m.Size() == 0);
  assert(m.Find(1) == nullptr);
  assert(!m.Contains(1));

  m.Insert(1, 10);
  m.Insert(2, 20);
  assert(!m.Empty());
  assert(m.Size() == 2);
  assert(m.Contains(1) && m.Contains(2));
  assert(m.Find(1) != nullptr && *m.Find(1) == 10);
  assert(m.Find(2) != nullptr && *m.Find(2) == 20);
  assert(m.Find(3) == nullptr);

  // Duplicate key: overwrite in place, no size growth.
  m.Insert(1, 111);
  assert(m.Size() == 2);
  assert(*m.Find(1) == 111);

  // operator[] default-inserts then returns a mutable reference.
  int &v = m[3];
  assert(m.Size() == 3);
  v = 30;
  assert(*m.Find(3) == 30);
  // operator[] on an existing key returns the current value slot.
  m[1] = 11;
  assert(*m.Find(1) == 11);

  assert(m.Erase(2));
  assert(m.Size() == 2);
  assert(!m.Contains(2));
  assert(m.Find(2) == nullptr);
  assert(!m.Erase(2));  // erase of a missing key reports false
  assert(m.Erase(1));
  assert(m.Size() == 1);
  printf("PASS: flat hash map basics\n");
}

void TestFlatHashMapGrowthAndReserve() {
  Uint32FlatMap<int> m;
  const int kCount = 1000;
  for (int i = 0; i < kCount; ++i) {
    m.Insert(static_cast<uint32_t>(i * 7), i);
  }
  assert(m.Size() == static_cast<size_t>(kCount));
  for (int i = 0; i < kCount; ++i) {
    const int *found = m.Find(static_cast<uint32_t>(i * 7));
    if (found == nullptr || *found != i) {
      fprintf(stderr, "FAIL: growth: key %d missing after rehash\n", i * 7);
      assert(false);
    }
  }
  assert(m.Find(1) == nullptr);  // 1 is not in the key set (i*7 pattern)

  m.Reserve(2000);
  assert(m.Size() == static_cast<size_t>(kCount));
  for (int i = 0; i < kCount; ++i) {
    assert(m.Contains(static_cast<uint32_t>(i * 7)));
  }

  m.Clear();
  assert(m.Empty() && m.Size() == 0);
  assert(!m.Contains(0));
  // Clear keeps the buffer: reinsert after clear must work.
  m.Insert(42, 4242);
  assert(*m.Find(42) == 4242);
  printf("PASS: flat hash map growth and reserve\n");
}

void TestFlatHashMapEraseProbeRepair() {
  // Maximal collision chain at home slot 0.
  FlatHashMap<uint32_t, int, FixedHash0, Uint32Equal> m;
  const int kN = 10;
  for (int i = 0; i < kN; ++i) {
    m.Insert(static_cast<uint32_t>(i), i);
  }
  assert(m.Size() == static_cast<size_t>(kN));

  // Remove a middle element: ShiftBack must pull the successors down.
  assert(m.Erase(3));
  assert(!m.Contains(3));
  for (int i = 0; i < kN; ++i) {
    if (i == 3) {
      continue;
    }
    const int *found = m.Find(static_cast<uint32_t>(i));
    if (found == nullptr || *found != i) {
      fprintf(stderr, "FAIL: probe repair: key %d lost after middle erase\n", i);
      assert(false);
    }
  }

  // Remove the head of the chain, then reinsert a new colliding key.
  assert(m.Erase(0));
  m.Insert(100, 1000);
  for (int i = 1; i < kN; ++i) {
    if (i == 3) {
      continue;
    }
    assert(m.Contains(static_cast<uint32_t>(i)));
  }
  assert(m.Contains(100) && *m.Find(100) == 1000);

  // Erase everything one by one in shuffled order; survivors stay findable.
  std::vector<uint32_t> order = {5, 1, 7, 2, 4, 100, 9, 6, 8};
  for (uint32_t k : order) {
    assert(m.Erase(k));
    for (uint32_t live = 1; live < 10; ++live) {
      bool erased = (live == 3) || (live == 0);
      for (uint32_t done : order) {
        if (done == live) {
          erased = true;
        }
      }
      if (!erased) {
        assert(m.Contains(live));
      }
    }
  }
  assert(m.Empty());
  printf("PASS: flat hash map erase probe repair\n");
}

void TestFlatHashMapEraseWraparoundRepair() {
  // Chain wraps around the end of the bucket array (home slot = last).
  FlatHashMap<uint32_t, int, FixedHashLast, Uint32Equal> m;
  const int kN = 8;
  for (int i = 0; i < kN; ++i) {
    m.Insert(static_cast<uint32_t>(i), i);
  }
  // Erase from the middle of the wrapped chain; wraparound ShiftBack branch.
  assert(m.Erase(2));
  assert(m.Erase(5));
  for (int i = 0; i < kN; ++i) {
    if (i == 2 || i == 5) {
      continue;
    }
    const int *found = m.Find(static_cast<uint32_t>(i));
    if (found == nullptr || *found != i) {
      fprintf(stderr, "FAIL: wraparound repair: key %d lost\n", i);
      assert(false);
    }
  }
  printf("PASS: flat hash map erase wraparound repair\n");
}

void TestFlatHashMapIterators() {
  Uint32FlatMap<std::string> m;
  m.Insert(10, "ten");
  m.Insert(20, "twenty");
  m.Insert(30, "thirty");

  size_t iterCount = 0;
  std::unordered_set<uint32_t> seenKeys;
  for (auto it = m.begin(); it != m.end(); ++it) {
    ++iterCount;
    seenKeys.insert(it.Key());
    assert(it.Value() == "ten" || it.Value() == "twenty" || it.Value() == "thirty");
  }
  assert(iterCount == m.Size());
  assert(seenKeys.size() == 3);

  size_t forEachCount = 0;
  m.ForEach([&](const uint32_t &k, std::string &v) {
    ++forEachCount;
    (void)k;
    assert(!v.empty());
  });
  assert(forEachCount == 3);

  // Const iteration.
  const Uint32FlatMap<std::string> &cm = m;
  size_t constCount = 0;
  for (auto it = cm.begin(); it != cm.end(); ++it) {
    ++constCount;
  }
  assert(constCount == 3);
  printf("PASS: flat hash map iterators\n");
}

void TestUint64Maps() {
  Uint64FlatMap<int> m;
  const uint64_t kBig = 0x123456789ABCDEF0ULL;
  m.Insert(kBig, 7);
  assert(m.Contains(kBig) && *m.Find(kBig) == 7);
  for (uint64_t i = 0; i < 500; ++i) {
    m.Insert(i * 3 + 1, static_cast<int>(i));
  }
  assert(m.Size() == 501);
  assert(*m.Find(kBig) == 7);
  assert(*m.Find(901) == 300);
  assert(m.Erase(kBig));
  assert(!m.Contains(kBig));

  Uint64FlatSet s;
  assert(s.Insert(1));
  assert(!s.Insert(1));  // duplicate insert reports false
  assert(s.Insert(2));
  assert(s.Size() == 2);
  assert(s.Contains(1) && s.Contains(2));
  assert(s.Erase(1));
  assert(!s.Contains(1));
  assert(!s.Erase(1));
  s.Clear();
  assert(s.Empty());
  printf("PASS: uint64 flat map/set aliases\n");
}

void TestFlatHashSetProbeRepair() {
  FlatHashSet<uint32_t, FixedHash0, Uint32Equal> s;
  const int kN = 12;
  for (int i = 0; i < kN; ++i) {
    assert(s.Insert(static_cast<uint32_t>(i)));
  }
  assert(s.Size() == static_cast<size_t>(kN));
  assert(s.Erase(4));
  assert(s.Erase(0));
  for (int i = 0; i < kN; ++i) {
    if (i == 4 || i == 0) {
      continue;
    }
    if (!s.Contains(static_cast<uint32_t>(i))) {
      fprintf(stderr, "FAIL: set probe repair: key %d lost after erase\n", i);
      assert(false);
    }
  }
  assert(s.Insert(50));  // new colliding key lands in the repaired chain
  assert(s.Contains(50));
  printf("PASS: flat hash set probe repair\n");
}

void TestStringInternTable() {
  StringInternTable t;
  uint32_t a1 = t.Intern("alpha");
  uint32_t a2 = t.Intern(std::string("alpha"));
  assert(a1 == a2);  // same content -> same id
  uint32_t b1 = t.Intern("beta");
  assert(b1 != a1);
  assert(t.Has("alpha") && t.Has("beta"));
  assert(!t.Has("gamma"));
  assert(t.FindId("alpha") == a1);
  assert(t.FindId("beta") == b1);
  assert(t.FindId("gamma") == StringInternTable::kUnknownId);

  assert(t.GetString(a1) == "alpha");
  assert(t.GetString(b1) == "beta");

  // Ids are stable and never reused across many interns.
  std::vector<uint32_t> ids;
  for (int i = 0; i < 100; ++i) {
    ids.push_back(t.Intern("k" + std::to_string(i)));
  }
  for (int i = 0; i < 100; ++i) {
    assert(t.FindId("k" + std::to_string(i)) == ids[static_cast<size_t>(i)]);
    assert(t.GetString(ids[static_cast<size_t>(i)]) == "k" + std::to_string(i));
  }
  // Re-interning an existing string must not allocate a new id.
  assert(t.Intern("k0") == ids[0]);
  assert(t.Intern("k99") == ids[99]);
  printf("PASS: string intern table\n");
}

void TestOrderedHashMapBasics() {
  OrderedHashMap<uint32_t, int, Uint32Hash, Uint32Equal> m;
  assert(m.Empty() && m.Find(1) == nullptr);
  m.Insert(1, 10);
  m.Insert(2, 20);
  m.Insert(3, 30);
  assert(m.Size() == 3);
  assert(*m.Find(1) == 10 && *m.Find(2) == 20 && *m.Find(3) == 30);
  assert(m.Contains(2));
  assert(!m.Contains(4));

  // Overwrite in place.
  m.Insert(2, 222);
  assert(m.Size() == 3);
  assert(*m.Find(2) == 222);

  // operator[] default-insert + mutate.
  int &v = m[4];
  v = 40;
  assert(m.Size() == 4);
  assert(*m.Find(4) == 40);
  m[1] = 11;
  assert(*m.Find(1) == 11);

  assert(m.Erase(3));
  assert(m.Size() == 3);
  assert(!m.Contains(3));
  assert(!m.Erase(3));
  assert(!m.Erase(999));

  m.Clear();
  assert(m.Empty() && m.Size() == 0);
  m.Insert(9, 99);
  assert(*m.Find(9) == 99);
  printf("PASS: ordered hash map basics\n");
}

void TestOrderedHashMapInsertionOrder() {
  OrderedHashMap<std::string, int, std::hash<std::string>, std::equal_to<std::string>> m;
  m.Insert("a", 1);
  m.Insert("b", 2);
  m.Insert("c", 3);
  m.Insert("d", 4);
  m.Insert("e", 5);

  // Overwrite keeps the original position.
  m.Insert("b", 22);
  // Erase marks dead; relative order of survivors is unchanged.
  m.Erase("c");
  // New key appends at the end.
  m.Insert("f", 6);

  std::vector<std::string> order;
  for (auto it = m.begin(); it != m.end(); ++it) {
    order.push_back(it.Key());
  }
  std::vector<std::string> expect = {"a", "b", "d", "e", "f"};
  if (order != expect) {
    fprintf(stderr, "FAIL: ordered map iteration order changed\n");
    assert(false);
  }
  assert(m["b"] == 22);
  assert(m["f"] == 6);

  // ForEach yields the same order.
  std::vector<std::string> forEachOrder;
  m.ForEach([&](const std::string &k, int &) { forEachOrder.push_back(k); });
  assert(forEachOrder == expect);
  printf("PASS: ordered hash map insertion order\n");
}

void TestOrderedHashMapEraseCompaction() {
  OrderedHashMap<uint32_t, int, Uint32Hash, Uint32Equal> m;
  const int kN = 100;
  for (int i = 0; i < kN; ++i) {
    m.Insert(static_cast<uint32_t>(i), i);
  }
  // Erase every odd key.
  for (int i = 1; i < kN; i += 2) {
    assert(m.Erase(static_cast<uint32_t>(i)));
  }
  assert(m.Size() == 50);

  // Iteration yields exactly the even keys in order.
  int expect = 0;
  for (auto it = m.begin(); it != m.end(); ++it) {
    if (it.Key() != static_cast<uint32_t>(expect) || it.Value() != expect) {
      fprintf(stderr, "FAIL: compaction order: got key %u want %d\n", static_cast<unsigned>(it.Key()), expect);
      assert(false);
    }
    expect += 2;
  }
  assert(expect == 100);

  // Force a Rebuild (MaybeGrow / tombstone compaction) and re-verify.
  for (int i = 100; i < 180; ++i) {
    m.Insert(static_cast<uint32_t>(i), i);
  }
  assert(m.Size() == 130);
  for (int i = 0; i < 180; ++i) {
    // Erased odds 1..99 are gone; evens 0..98 and ALL of 100..179 are live.
    bool shouldHave = (i < 100 && i % 2 == 0) || i >= 100;
    if (shouldHave != m.Contains(static_cast<uint32_t>(i))) {
      fprintf(stderr, "FAIL: compaction membership: key %d shouldHave=%d\n", i, static_cast<int>(shouldHave));
      assert(false);
    }
  }

  // Reserve path (NextPow2) keeps everything findable.
  m.Reserve(1000);
  for (int i = 0; i < 180; ++i) {
    bool shouldHave = (i < 100 && i % 2 == 0) || i >= 100;
    assert(m.Contains(static_cast<uint32_t>(i)) == shouldHave);
  }

  // Iteration order after compaction: evens 0..98 in order, then 100..179.
  std::vector<int> expectOrder;
  for (int i = 0; i < 100; i += 2) {
    expectOrder.push_back(i);
  }
  for (int i = 100; i < 180; ++i) {
    expectOrder.push_back(i);
  }
  size_t pos = 0;
  for (auto it = m.begin(); it != m.end(); ++it) {
    assert(it.Key() == static_cast<uint32_t>(expectOrder[pos]));
    assert(it.Value() == expectOrder[pos]);
    ++pos;
  }
  assert(pos == expectOrder.size());
  printf("PASS: ordered hash map erase compaction\n");
}

}  // namespace

int main() {
  TestFlatHashMapBasics();
  TestFlatHashMapGrowthAndReserve();
  TestFlatHashMapEraseProbeRepair();
  TestFlatHashMapEraseWraparoundRepair();
  TestFlatHashMapIterators();
  TestUint64Maps();
  TestFlatHashSetProbeRepair();
  TestStringInternTable();
  TestOrderedHashMapBasics();
  TestOrderedHashMapInsertionOrder();
  TestOrderedHashMapEraseCompaction();
  printf("All flat hash map container tests passed.\n");
  return 0;
}
