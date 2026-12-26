// Unit tests for the GC allocation pool (lang/c/vm/gc.h): SlabAllocator
// size classes and reuse, the GcNew/GcRef/GcUnref lifecycle (including the
// guarded no-op at count 0 and the immediate free at the last unref), the
// GcStringPool interning contract, temp roots and the disable guard. These
// paths are the foundation every container and string operation rides on;
// the mem suite observes them only indirectly through RSS slopes.
//
// Heavy UT (needs_lang_obj): GcNew/GcUnref/CallFinalizer resolve in gc.cc,
// which is linked through the language-runtime archive (same build contract
// as tests/ut/recursive_addsub).

#include "vm/gc.h"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace lang;
using lang::vm::GcBytes;
using lang::vm::GcCollector;
using lang::vm::GcHeader;
using lang::vm::GcNew;
using lang::vm::GcRef;
using lang::vm::GcString;
using lang::vm::GcStringPool;
using lang::vm::GcType_Bytes;
using lang::vm::GcType_String;
using lang::vm::GcUnref;
using lang::vm::IsInterned;
using lang::vm::kInternedFlag;

namespace {

int Refcount(const void *gcObj) {
  auto *h = reinterpret_cast<const GcHeader *>(gcObj);
  return h->refcount.load(std::memory_order_relaxed);
}

// The slab poisons free slots (canary at offset 8, AL_SLAB_POISON defaults
// on), and Free treats an intact canary as a double free. Contract: a slot
// must be written between Alloc and Free - GcNew always does (the header's
// marked byte lands at offset 8). Raw allocations below honor that by
// clearing the memory before every Free.
static void UseAndFree(lang::vm::SlabAllocator &slab, void *p, size_t size) {
  memset(p, 0xAB, size);
  slab.Free(p, size);
}

void TestSlabSizeClassesAndReuse() {
  auto &slab = GcCollector::instance().slab();

  // The documented size classes allocate and return distinct slots.
  const size_t sizes[] = {64, 96, 128, 176};
  std::vector<void *> held;
  for (size_t sz : sizes) {
    void *p = slab.Alloc(sz);
    if (p == nullptr) {
      fprintf(stderr, "FAIL: slab Alloc(%zu) returned null\n", sz);
      assert(false);
    }
    memset(p, 0xCD, sz);  // occupy the slot (clears the poison canary)
    held.push_back(p);
  }
  for (size_t i = 0; i < held.size(); ++i) {
    for (size_t j = i + 1; j < held.size(); ++j) {
      assert(held[i] != held[j]);
    }
  }

  // Free-then-alloc of the same size hands the slot straight back (the
  // per-thread freelist is LIFO), without touching fresh slab pages.
  void *p1 = slab.Alloc(64);
  memset(p1, 0xCD, 64);
  slab.Free(p1, 64);
  void *p2 = slab.Alloc(64);
  assert(p2 == p1);
  UseAndFree(slab, p2, 64);

  // Many live allocations of one class stay distinct.
  std::vector<void *> many;
  for (int i = 0; i < 500; ++i) {
    void *p = slab.Alloc(96);
    memset(p, 0xCD, 96);
    many.push_back(p);
  }
  for (size_t i = 0; i < many.size(); ++i) {
    for (size_t j = i + 1; j < many.size(); ++j) {
      assert(many[i] != many[j]);
    }
  }
  for (void *p : many) {
    slab.Free(p, 96);
  }
  // Each slot returns to its own size-class bucket.
  for (size_t i = 0; i < held.size(); ++i) {
    slab.Free(held[i], sizes[i]);
  }
  printf("PASS: slab size classes and slot reuse\n");
}

void TestSlabMallocFallback() {
  auto &slab = GcCollector::instance().slab();
  size_t allocsBefore = slab.MallocAllocs();
  size_t freesBefore = slab.MallocFrees();

  // Above the largest slab class (8192) -> malloc fallback.
  void *p = slab.Alloc(10000);
  assert(p != nullptr);
  assert(slab.MallocAllocs() == allocsBefore + 1);
  memset(p, 0xAB, 10000);  // the fallback memory is writable like malloc's

  slab.Free(p, 10000);
  assert(slab.MallocFrees() == freesBefore + 1);
  printf("PASS: slab malloc fallback for oversized allocations\n");
}

void TestGcNewHeaderAndLifecycle() {
  auto &gc = GcCollector::instance();
  size_t liveBefore = gc.LiveObjectCount();

  auto *gs = GcNew<GcString>("lifecycle");
  // Fresh object header contract.
  assert(Refcount(gs) == 0);
  assert(gs->header.type == GcType_String);
  assert(gs->header.marked);
  assert(gc.LiveObjectCount() == liveBefore + 1);
  assert(gs->data == "lifecycle");

  // Guarded no-op: unref at count 0 owns nothing and must not free.
  GcUnref(&gs->header);
  assert(gc.LiveObjectCount() == liveBefore + 1);

  // Reference cycle to zero frees immediately (finalizer + child unref +
  // FreeObject all run outside any collection).
  GcRef(&gs->header);
  GcRef(&gs->header);
  assert(Refcount(gs) == 2);
  GcUnref(&gs->header);
  assert(Refcount(gs) == 1);
  GcUnref(&gs->header);  // last unref: freed (raw reads now UB, count via list)
  assert(gc.LiveObjectCount() == liveBefore);
  printf("PASS: GcNew header contract and refcount lifecycle\n");
}

void TestGcBytesPayload() {
  auto *gb = GcNew<GcBytes>(std::string("abc"));
  assert(gb->header.type == GcType_Bytes);
  assert(gb->ByteLen() == 3);
  assert(memcmp(gb->data.data(), "abc", 3) == 0);

  // Embedded NULs survive the byte payload end to end.
  auto *nul = GcNew<GcBytes>(std::string("a\0b", 3));
  assert(nul->ByteLen() == 3);
  assert(memcmp(nul->data.data(), "a\0b", 3) == 0);
  printf("PASS: GcBytes payload\n");
}

void TestGcStringPoolInterning() {
  GcStringPool pool;
  auto &gc = GcCollector::instance();
  size_t liveBefore = gc.LiveObjectCount();

  GcString *a = pool.Intern("dup");
  GcString *b = pool.Intern(std::string("dup"));
  assert(a == b);  // content-keyed: same string -> same allocation
  assert(IsInterned(&a->header));
  assert((Refcount(a) & kInternedFlag) != 0);  // interned flag set on the count
  assert(a->data == "dup");

  GcString *c = pool.Intern("other");
  assert(c != a && c->data == "other");

  // Length-aware overload: embedded NULs must not truncate to "".
  GcString *nul = pool.Intern("a\0b", 3);
  assert(nul != a && nul->data.size() == 3);
  assert(memcmp(nul->data.data(), "a\0b", 3) == 0);

  // Null pointer interns the empty string (defensive overload).
  GcString *empty = pool.Intern(static_cast<const char *>(nullptr));
  assert(empty->data.empty());
  assert(pool.Intern("") == empty);  // and it dedups with a real ""

  // StoreUnique never dedups: every call is a fresh allocation.
  GcString *u1 = pool.StoreUnique(std::string("unique"));
  GcString *u2 = pool.StoreUnique(std::string("unique"));
  assert(u1 != u2);
  assert(u1->data == "unique" && u2->data == "unique");
  GcUnref(&u1->header);
  GcUnref(&u2->header);  // StoreUnique allocations start at count 0

  // Clear drops the map; a re-intern allocates a new string.
  GcString *old = pool.Intern("again");
  pool.Clear();
  GcString *fresh = pool.Intern("again");
  assert(fresh != old);
  assert(fresh->data == "again");
  printf("PASS: GcStringPool interning\n");
}

void TestInternedSurviveUnref() {
  // The interned flag lives in the refcount word's high bit: an interned
  // string (count 1 + flag) survives user unrefs because the count stays
  // positive while the flag bits hold. The pool owns its strings; they are
  // only released by Clear/ReleaseAll, never by the unref free path.
  auto &gc = GcCollector::instance();
  size_t liveBefore = gc.LiveObjectCount();
  GcStringPool pool;
  GcString *gs = pool.Intern("pinned");
  size_t liveWithIntern = gc.LiveObjectCount();
  assert(liveWithIntern > liveBefore);

  GcUnref(&gs->header);  // 1+flag -> flag: still alive, still interned
  assert(gc.LiveObjectCount() == liveWithIntern);
  assert(IsInterned(&gs->header));
  GcUnref(&gs->header);  // eats into the flag bits: alive, flag consumed
  assert(gc.LiveObjectCount() == liveWithIntern);
  printf("PASS: interned strings survive user unrefs\n");
}

void TestTempRoots() {
  // The temp-root registry is shared across threads (any safepoint-barrier
  // collector must see every thread's registrations), so it is read through
  // SnapshotTempRoots() rather than a direct reference.
  auto &gc = GcCollector::instance();
  auto *h1 = GcNew<GcString>("root1");
  auto *h2 = GcNew<GcString>("root2");
  // The registration pins one reference (Add/Remove balance); a FULL-mode
  // object rests at rc 0, so the rooted window must hold a caller reference
  // the way every runtime registration does - a remove reclaims an
  // only-pinned newborn by design, and this test pins the registry
  // contracts (ordering, guard pairing, the non-root no-op), not the
  // reclamation of unpinned newborns.
  GcRef(&h1->header);
  GcRef(&h2->header);

  auto roots = [&gc]() { return gc.SnapshotTempRoots(); };
  assert(roots().empty());
  gc.AddTempRoot(&h1->header);
  gc.AddTempRoot(&h2->header);
  assert(roots().size() == 2);
  assert(roots()[0] == &h1->header);
  assert(roots()[1] == &h2->header);

  gc.RemoveTempRoot(&h1->header);
  assert(roots().size() == 1);
  assert(roots()[0] == &h2->header);
  gc.RemoveTempRoot(&h1->header);  // removing a non-root is a no-op
  assert(roots().size() == 1);

  {
    GcCollector::TempRootGuard guard(&h1->header);
    assert(roots().size() == 2);
  }  // RAII removes the root even on exceptions
  assert(roots().size() == 1);
  gc.RemoveTempRoot(&h2->header);
  assert(roots().empty());
  GcUnref(&h1->header);
  GcUnref(&h2->header);
  printf("PASS: temp roots and guard\n");
}

void TestDisableGuard() {
  auto &gc = GcCollector::instance();
  assert(GcCollector::DisableDepth() == 0);
  gc.DisableGC();
  assert(GcCollector::DisableDepth() == 1);
  gc.DisableGC();
  assert(GcCollector::DisableDepth() == 2);
  gc.EnableGC();
  assert(GcCollector::DisableDepth() == 1);
  gc.EnableGC();
  assert(GcCollector::DisableDepth() == 0);
  printf("PASS: GC disable guard\n");
}

}  // namespace

int main() {
  // These tests pin the RAW RC lifecycle contracts: a GcNew'd object rests
  // at refcount 0 and an unref at count 0 is a guarded no-op. Under the
  // cycle collector (the process default) every object is born holding the
  // collector's birth pin (rc=1) - a mutator unref at that floor would be a
  // contract violation, not a no-op. The suite's cycle-mode birth contract
  // is covered end-to-end by the ALang gc suite; pin the forensic sweep so
  // the raw invariants stay asserted here. Must precede the first collector
  // use (the mode switch initializes lazily).
#if defined(_WIN32)
  _putenv_s("AL_GC_MODE", "full");
#else
  setenv("AL_GC_MODE", "full", 1);
#endif
  // Keep incidental allocations from tripping the collection threshold
  // mid-test: these tests pin pool behavior, not collection timing.
  GcCollector::instance().SetThreshold(1 << 30);

  TestSlabSizeClassesAndReuse();
  TestSlabMallocFallback();
  TestGcNewHeaderAndLifecycle();
  TestGcBytesPayload();
  TestGcStringPoolInterning();
  TestInternedSurviveUnref();
  TestTempRoots();
  TestDisableGuard();
  printf("All gc pool tests passed.\n");
  return 0;
}
