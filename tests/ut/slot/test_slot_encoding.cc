// Unit tests for the Slot NaN-boxing value type (lang/c/vm/vm.h) - the
// universal value representation every VM subsystem builds on. The encoding
// contract is the part .al tests cannot observe directly: tag layout, the
// Int47 inline / Int64Box heap boundary, NaN canonicalization, the -inf
// sentinel, sub-tag payloads, refcounting across copy/move/assign, and the
// SlotHash/SlotEqual container semantics.
//
// Heavy UT (needs_lang_obj): the box path and the object-slot lifecycle
// call GcNew/GcUnref, whose inline bodies reference gc.cc/vm.cc symbols
// (same build contract as tests/ut/recursive_addsub). Raw-bit assertions
// read slot.data_ directly (public by design for the container fast paths).

#include "vm/vm.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <sstream>
#include <unordered_map>

using namespace lang;
using lang::vm::AddWrap64;
using lang::vm::ExceptionInfo;
using lang::vm::GcBytes;
using lang::vm::GcCollector;
using lang::vm::GcNew;
using lang::vm::GcRef;
using lang::vm::GcString;
using lang::vm::GcUnref;
using lang::vm::MulWrap64;
using lang::vm::Slot;
using lang::vm::SlotBool;
using lang::vm::SlotEqual;
using lang::vm::SlotFloat;
using lang::vm::SlotHash;
using lang::vm::SlotInt;
using lang::vm::SlotInvalid;
using lang::vm::SlotString;
using lang::vm::SlotVoid;
using lang::vm::SubWrap64;

namespace {

int Refcount(const void *gcObj) {
  auto *h = reinterpret_cast<const lang::vm::GcHeader *>(gcObj);
  return h->refcount.load(std::memory_order_relaxed);
}

void TestDefaultAndInvalid() {
  Slot s;
  assert(s.IsInvalid());
  assert(s.Type() == SlotInvalid);
  assert(s.Tag() == Slot::kTagMisc);
  assert(s.SubTag() == Slot::kSubInvalid);
  assert(!s.IsInt() && !s.IsDouble() && !s.IsBool());

  Slot cleared;
  Slot::RawClear(cleared);
  assert(cleared.IsInvalid());

  // End/Void/Bool misc payloads.
  Slot end = Slot::End();
  assert(end.Type() == lang::vm::SlotEnd);
  Slot voidSlot = Slot::Void();
  assert(voidSlot.IsVoid());
  assert(voidSlot.Type() == SlotVoid);
  assert(Slot::Bool(true).GetBool());
  assert(!Slot::Bool(false).GetBool());
  assert(Slot::Bool(true).IsBool() && Slot::Bool(false).IsBool());
  assert(Slot::Bool(true).Type() == SlotBool);
  assert(Slot::Bool(true).data_ == (Slot::kTagMisc | (Slot::kSubBoolTrue << Slot::kSubTagShift)));
  assert(Slot::Bool(false).data_ == (Slot::kTagMisc | (Slot::kSubBoolFalse << Slot::kSubTagShift)));
  printf("PASS: slot default/invalid/misc subtags\n");
}

void TestInt47Inline() {
  const int64_t cases[] = {0, 1, -1, 42, -42, 1000000, -1000000, Slot::kInt47Max, Slot::kInt47Min};
  for (int64_t v : cases) {
    Slot s = Slot::Int(v);
    if (!s.IsInlineInt() || !s.IsInt() || s.IsInt64Box() || s.GetInt() != v || s.GetInlineInt() != v) {
      fprintf(stderr, "FAIL: inline int %lld mis-encoded (inline=%d box=%d get=%lld)\n", static_cast<long long>(v),
              static_cast<int>(s.IsInlineInt()), static_cast<int>(s.IsInt64Box()), static_cast<long long>(s.GetInt()));
      assert(false);
    }
    assert(s.Type() == SlotInt);
    assert(s.data_ == (Slot::kTagInt | (static_cast<uint64_t>(v) & Slot::kPtrMask)));
  }

  // Values just inside the boundary stay inline.
  assert(Slot::Int(Slot::kInt47Max).IsInlineInt());
  assert(Slot::Int(Slot::kInt47Min).IsInlineInt());
  printf("PASS: slot inline Int47 encoding\n");
}

void TestInt64BoxBoundary() {
  const int64_t cases[] = {
    Slot::kInt47Max + 1,
    Slot::kInt47Min - 1,
    Slot::kInt47Min * 2,
    Slot::kInt47Max * 2,
    std::numeric_limits<int64_t>::max(),
    std::numeric_limits<int64_t>::min(),
    4611686018427387904LL,   // 2^62
    -4611686018427387904LL,  // -2^62
  };
  for (int64_t v : cases) {
    Slot s = Slot::Int(v);
    if (!s.IsInt64Box() || !s.IsInt() || s.IsInlineInt() || s.GetInt() != v) {
      fprintf(stderr, "FAIL: boxed int %lld mis-encoded (box=%d get=%lld)\n", static_cast<long long>(v),
              static_cast<int>(s.IsInt64Box()), static_cast<long long>(s.GetInt()));
      assert(false);
    }
    assert(s.Type() == SlotInt);
    assert((s.data_ & Slot::kTopMask) == Slot::kTagInt64Box);
  }

  // Two independent boxes of the same value decode equal (distinct GcBytes
  // allocations, compared by value through GetInt).
  Slot a = Slot::Int(Slot::kInt47Max + 1);
  Slot b = Slot::Int(Slot::kInt47Max + 1);
  assert(a.data_ != b.data_);  // distinct boxes
  assert(a.GetInt() == b.GetInt());
  assert(SlotEqual{}(a, b));

  // Box payload is a live GcBytes holding the 8-byte value.
  auto *gb = reinterpret_cast<GcBytes *>(a.data_ & Slot::kPtrMask);
  int64_t raw = 0;
  memcpy(&raw, gb->data.data(), sizeof(raw));
  assert(raw == Slot::kInt47Max + 1);
  assert(Refcount(gb) >= 1);  // GcRef'd at box creation, survives without roots
  printf("PASS: slot Int64Box boundary\n");
}

void TestStoreInt() {
  // Fast path: inline dst + in-range result stays inline.
  Slot dst = Slot::Int(1);
  Slot::StoreInt(dst, 100);
  assert(dst.IsInlineInt() && dst.GetInt() == 100);

  // Out-of-range result into an inline dst boxes.
  Slot::StoreInt(dst, Slot::kInt47Max + 5);
  assert(dst.IsInt64Box() && dst.GetInt() == Slot::kInt47Max + 5);

  // Non-int dst (float) goes through the general path.
  Slot fdst = Slot::Float(0.5);
  Slot::StoreInt(fdst, 7);
  assert(fdst.IsInlineInt() && fdst.GetInt() == 7);

  // Extremes survive StoreInt round trips.
  Slot::StoreInt(fdst, std::numeric_limits<int64_t>::min());
  assert(fdst.GetInt() == std::numeric_limits<int64_t>::min());
  Slot::StoreInt(fdst, std::numeric_limits<int64_t>::max());
  assert(fdst.GetInt() == std::numeric_limits<int64_t>::max());
  printf("PASS: slot StoreInt fast/general paths\n");
}

void TestWrap64() {
  constexpr int64_t kMax = std::numeric_limits<int64_t>::max();
  constexpr int64_t kMin = std::numeric_limits<int64_t>::min();
  assert(AddWrap64(kMax, 1) == kMin);
  assert(AddWrap64(kMin, -1) == kMax);
  assert(SubWrap64(kMin, 1) == kMax);
  assert(SubWrap64(kMax, -1) == kMin);
  assert(MulWrap64(kMin, -1) == kMin);
  assert(MulWrap64(kMax, 2) == -2);
  // Sanity on non-overflowing values.
  assert(AddWrap64(20, 22) == 42);
  assert(SubWrap64(50, 8) == 42);
  assert(MulWrap64(6, 7) == 42);
  printf("PASS: slot wrap64 arithmetic\n");
}

void TestFloatEncoding() {
  const double finite[] = {0.5, -0.5, 1e308, -1e308, 123.25, 0.0};
  for (double v : finite) {
    Slot s = Slot::Float(v);
    assert(s.IsDouble() && !s.IsInt());
    assert(s.Type() == SlotFloat);
    assert(s.GetFloat() == v);
  }

  // Subnormal round trip.
  Slot sub = Slot::Float(std::numeric_limits<double>::denorm_min());
  assert(sub.GetFloat() == std::numeric_limits<double>::denorm_min());

  // -0.0 keeps its sign bit and stays a plain double.
  Slot negZero = Slot::Float(-0.0);
  assert(negZero.IsDouble());
  assert(std::signbit(negZero.GetFloat()));

  // +inf passes through untouched.
  Slot posInf = Slot::Float(std::numeric_limits<double>::infinity());
  assert(posInf.IsDouble() && std::isinf(posInf.GetFloat()) && posInf.GetFloat() > 0);
  assert(posInf.data_ == 0x7FF0000000000000ULL);

  // -inf: raw bits collide with kTagMisc, re-encoded as the sentinel.
  Slot negInf = Slot::Float(-std::numeric_limits<double>::infinity());
  assert(negInf.IsDouble() && negInf.Type() == SlotFloat);
  assert(std::isinf(negInf.GetFloat()) && negInf.GetFloat() < 0);
  assert(negInf.data_ == Slot::kNegInfSentinel);

  // Every NaN flavor canonicalizes to +nan (0x7FF8...): a sign-set NaN bit
  // pattern collides with the tag space and must never leak through.
  const double nans[] = {std::nan(""), -std::nan(""), std::nan("123")};
  for (double v : nans) {
    Slot s = Slot::Float(v);
    assert(s.data_ == 0x7FF8000000000000ULL);
    assert(s.IsDouble() && std::isnan(s.GetFloat()));
    assert(s.Type() == SlotFloat);
  }
  printf("PASS: slot float encoding and NaN canonicalization\n");
}

void TestMiscPayloads() {
  Slot op = Slot::Ops(lang::ops::Op_add);
  assert(op.Type() == lang::vm::SlotOps);
  assert(op.GetOp() == lang::ops::Op_add);
  assert(op.SubTag() == Slot::kSubOps);

  Slot intr = Slot::Intrinsic(lang::vm::intrinsic::IntrinsicType_len);
  assert(intr.Type() == lang::vm::SlotIntrinsic);
  assert(intr.GetIntrinsic() == lang::vm::intrinsic::IntrinsicType_len);
  assert(intr.SubTag() == Slot::kSubIntrinsic);

  Slot nc = Slot::NativeClass(123456);
  assert(nc.Type() == lang::vm::SlotNativeClass);
  assert(nc.GetNativeClassIndex() == 123456);

  int x = 42;
  Slot p = Slot::Ptr(&x);
  assert(p.IsPtr() && p.Type() == lang::vm::SlotPtr);
  assert(p.GetPtr() == &x);
  Slot t = Slot::Tensor(&x);
  assert(t.Type() == lang::vm::SlotTensor && t.GetPtr() == &x);

  // Raw round trip through the explicit raw constructor.
  Slot raw(op.data_);
  assert(raw.data_ == op.data_ && raw.GetOp() == lang::ops::Op_add);
  printf("PASS: slot misc payloads (ops/intrinsic/native-class/ptr)\n");
}

void TestNullFactories() {
  // Null pointers produce an invalid (kTagMisc) slot, never a null-deref tag.
  assert(Slot::String(nullptr).IsInvalid());
  assert(Slot::Bytes(nullptr).IsInvalid());
  assert(Slot::InternedString(nullptr).IsInvalid());
  assert(Slot::MakeTypeType(nullptr).IsInvalid());
  assert(Slot::Coro(nullptr).IsInvalid());
  assert(Slot::Exception(nullptr).IsInvalid());
  assert(Slot::MakeObject(nullptr).IsInvalid());
  assert(Slot::MakeIterator(nullptr).IsInvalid());
  assert(Slot::MakeCallable(nullptr, Slot::kTagFunction).IsInvalid());
  printf("PASS: slot null factories\n");
}

void TestObjectSlotLifecycle() {
  auto &gc = GcCollector::instance();
  size_t liveBefore = gc.LiveObjectCount();

  // Full cycle: creation ref -> 0 frees the object.
  {
    auto *gs = GcNew<GcString>("lifecycle");
    assert(Refcount(gs) == 0);
    Slot a = Slot::String(gs);  // GcRef -> 1
    assert(Refcount(gs) == 1 && a.IsString() && a.GetString() == gs && a.Type() == SlotString);
    {
      Slot b = a;  // copy -> 2
      assert(Refcount(gs) == 2);
    }
    assert(Refcount(gs) == 1);
    {
      Slot c = std::move(a);  // move: count unchanged, source invalidated
      assert(Refcount(gs) == 1);
      assert(a.IsInvalid());
    }  // c destroyed: gs freed (it held the only reference)
    assert(gc.LiveObjectCount() == liveBefore);
  }
  assert(gc.LiveObjectCount() == liveBefore);

  // Copy/move assignment transitions.
  {
    auto *gs = GcNew<GcString>("assign");
    Slot holder;
    assert(holder.IsInvalid());
    holder = Slot::String(gs);  // invalid -> object: +1
    assert(Refcount(gs) == 1);
    Slot other = Slot::String(gs);
    holder = other;  // object -> same object: release old (+0 net after retain)
    assert(Refcount(gs) == 2);
    holder = Slot::Float(1.5);  // object -> storeless: -1
    assert(Refcount(gs) == 1);
    holder = std::move(other);  // move-assign: takes the ref, source cleared
    assert(Refcount(gs) == 1);
    assert(other.IsInvalid());
    // Self-assignment guards (both forms) must be no-ops.
    Slot &alias = holder;
    holder = alias;
    assert(Refcount(gs) == 1 && holder.GetString() == gs);
    holder = std::move(holder);  // NOLINT: pins the this==&other guard
    assert(Refcount(gs) == 1 && holder.GetString() == gs);
  }  // freed: count 1 -> 0
  assert(gc.LiveObjectCount() == liveBefore);

  // GcBytes slots behave identically: unref to zero frees immediately.
  {
    auto *gb = GcNew<GcBytes>(std::string("bytes"));
    {
      Slot b = Slot::Bytes(gb);
      assert(b.IsBytes() && b.GetBytes() == gb && Refcount(gb) == 1);
    }
    assert(gc.LiveObjectCount() == liveBefore);  // freed by the last unref
  }
  printf("PASS: slot object lifecycle and refcounting\n");
}

void TestInternedStringBorrowedRef() {
  auto *gs = GcNew<GcString>("interned");
  GcRef(&gs->header);  // pool-style owner hold
  int before = Refcount(gs);

  Slot s = Slot::InternedString(gs);
  assert(s.IsInternedString() && s.IsString() && s.Type() == SlotString);
  assert(s.GetString() == gs);
  assert(Refcount(gs) == before);  // borrowed: no ref taken

  {
    Slot copy = s;
    assert(Refcount(gs) == before);  // copy of a borrowed ref stays borrowed
  }
  assert(Refcount(gs) == before);  // destroy releases nothing
  GcUnref(&gs->header);
  printf("PASS: slot interned-string borrowed refs\n");
}

void TestHashAndEqual() {
  SlotHash hash;
  SlotEqual equal;

  // Int equality across encodings and hash stability.
  assert(hash(Slot::Int(5)) == hash(Slot::Int(5)));
  assert(equal(Slot::Int(5), Slot::Int(5)));
  assert(!equal(Slot::Int(5), Slot::Int(6)));
  Slot boxA = Slot::Int(Slot::kInt47Max + 7);
  Slot boxB = Slot::Int(Slot::kInt47Max + 7);
  assert(hash(boxA) == hash(boxB));  // value-keyed, not pointer-keyed
  assert(equal(boxA, boxB));

  // Float semantics: -0.0 == 0.0 (IEEE compare via the double path). Two
  // NaNs both carry the canonical +nan pattern, so the raw-bits fast path
  // makes them compare equal to themselves (bit-distinct doubles reach the
  // GetFloat() comparison; canonicalization leaves no distinct NaN bits).
  assert(equal(Slot::Float(-0.0), Slot::Float(0.0)));
  assert(equal(Slot::Float(0.5), Slot::Float(0.5)));
  assert(equal(Slot::Float(std::nan("")), Slot::Float(std::nan(""))));
  // int 5 vs float 5.0 are distinct types.
  assert(!equal(Slot::Int(5), Slot::Float(5.0)));

  // String content equality across distinct allocations.
  auto *s1 = GcNew<GcString>("same");
  auto *s2 = GcNew<GcString>("same");
  auto *s3 = GcNew<GcString>("different");
  Slot a = Slot::String(s1);
  Slot b = Slot::String(s2);
  Slot c = Slot::String(s3);
  assert(a.data_ != b.data_);
  assert(equal(a, b) && !equal(a, c));
  assert(hash(a) == hash(b));  // content-keyed hash

  // bool vs int never cross-compare equal.
  assert(!equal(Slot::Bool(true), Slot::Int(1)));

  // unordered_map keyed by Slot end-to-end.
  std::unordered_map<Slot, int, SlotHash, SlotEqual> m;
  m[Slot::Int(1)] = 1;
  m[Slot::Int(2)] = 2;
  m[Slot::Float(0.5)] = 3;
  m[Slot::String(GcNew<GcString>("key"))] = 4;
  m[Slot::Int(Slot::kInt47Max + 9)] = 5;
  assert(m.size() == 5);
  assert(m.at(Slot::Int(1)) == 1);
  assert(m.at(Slot::Int(2)) == 2);
  assert(m.at(Slot::Float(0.5)) == 3);
  assert(m.at(Slot::String(GcNew<GcString>("key"))) == 4);  // content lookup
  assert(m.at(Slot::Int(Slot::kInt47Max + 9)) == 5);        // box-value lookup
  printf("PASS: slot hash/equal semantics\n");
}

void TestSlotStrRendering() {
  std::stringstream ss;
  lang::vm::GetSlotStr(Slot::Int(42), ss);
  assert(ss.str() == "42");

  std::stringstream ssneg;
  lang::vm::GetSlotStr(Slot::Int(-7), ssneg);
  assert(ssneg.str() == "-7");

  std::stringstream ssbox;
  lang::vm::GetSlotStr(Slot::Int(Slot::kInt47Max + 1), ssbox);
  assert(ssbox.str() == "140737488355328");

  std::stringstream ssb1;
  lang::vm::GetSlotStr(Slot::Bool(true), ssb1);
  assert(ssb1.str() == "true");
  std::stringstream ssb2;
  lang::vm::GetSlotStr(Slot::Bool(false), ssb2);
  assert(ssb2.str() == "false");

  // Exactly representable doubles render without noise at max_digits10.
  std::stringstream ssf1;
  lang::vm::GetSlotStr(Slot::Float(0.5), ssf1);
  assert(ssf1.str() == "0.5");
  std::stringstream ssf2;
  lang::vm::GetSlotStr(Slot::Float(2.5), ssf2);
  assert(ssf2.str() == "2.5");

  // Type-name strings.
  assert(std::string(lang::vm::GetSlotTypeStr(Slot::Int(1))) == "int");
  assert(std::string(lang::vm::GetSlotTypeStr(Slot::Float(1.0))) == "float");
  assert(std::string(lang::vm::GetSlotTypeStr(Slot::Bool(true))) == "bool");
  assert(std::string(lang::vm::GetSlotTypeStr(Slot::Void())) == "void");
  assert(std::string(lang::vm::GetSlotTypeStr(Slot::Ptr(nullptr))) == "ptr");
  assert(std::string(lang::vm::GetSlotTypeStr(Slot::Ops(lang::ops::Op_add))) == "ops");
  assert(std::string(lang::vm::GetSlotTypeStr(Slot::NativeClass(3))) == "class");
  printf("PASS: slot str rendering\n");
}

void TestExceptionSlots() {
  auto &gc = GcCollector::instance();
  size_t liveBefore = gc.LiveObjectCount();

  auto *typed = GcNew<ExceptionInfo>();
  typed->className = "ValueError";
  {
    Slot e = Slot::Exception(typed);
    assert(e.IsException() && e.GetException() == typed);
    assert(e.Type() == lang::vm::SlotException);
    assert(Refcount(typed) == 1);
    // Typed exception renders its class name; the bare payload does not.
    assert(std::string(lang::vm::GetSlotTypeStr(e)) == "ValueError");
  }  // last unref frees the object (freelist reuse makes raw reads UB)
  assert(gc.LiveObjectCount() == liveBefore);

  auto *bare = GcNew<ExceptionInfo>();
  bare->className = "";
  {
    Slot e = Slot::Exception(bare);
    assert(std::string(lang::vm::GetSlotTypeStr(e)) == "exception");
  }
  assert(gc.LiveObjectCount() == liveBefore);
  printf("PASS: slot exception payload\n");
}

}  // namespace

int main() {
  // The lifecycle tests assert the RAW RC contract: a GcNew'd object rests
  // at refcount 0 before its first Slot takes a reference. Under the cycle
  // collector (the process default) objects are born holding the collector's
  // birth pin (rc=1), which the first real reference releases - same
  // observable counts from the first GcRef on, but the pre-reference floor
  // differs. The suite's cycle-mode birth contract is covered end-to-end by
  // the ALang gc suite; pin the forensic sweep so the raw floor stays
  // asserted here. Must precede the first collector use (the mode switch
  // initializes lazily).
#if defined(_WIN32)
  _putenv_s("AL_GC_MODE", "full");
#else
  setenv("AL_GC_MODE", "full", 1);
#endif
  // Keep incidental allocations from ever tripping the collection
  // threshold mid-test: these tests pin encoding/lifecycle behavior,
  // not collection timing.
  GcCollector::instance().SetThreshold(1 << 30);

  TestDefaultAndInvalid();
  TestInt47Inline();
  TestInt64BoxBoundary();
  TestStoreInt();
  TestWrap64();
  TestFloatEncoding();
  TestMiscPayloads();
  TestNullFactories();
  TestObjectSlotLifecycle();
  TestInternedStringBorrowedRef();
  TestHashAndEqual();
  TestSlotStrRendering();
  TestExceptionSlots();
  printf("All slot encoding tests passed.\n");
  return 0;
}
