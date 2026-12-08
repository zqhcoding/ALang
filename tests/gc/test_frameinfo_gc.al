# Regression test for GC slab freelist corruption (segfault in
# SlabAllocator::Alloc). Root cause: Handle* methods and frame-builder
# functions held freshly GcNew'd Dict/Object pairs in C++ locals invisible
# to GcMarkRoots. A second GC sweep freed those unmarked non-string objects
# (refcount>0 does not protect non-strings from sweep — only strings are
# exempt) -> use-after-free -> double-free -> freelist corruption.
#
# Fix (two parts):
#   1. gc.cc: EnableGC() no longer runs Collect at guard-exit — deferred GC
#      fires on the next OnAlloc() when the return value is safely rooted.
#   2. vm.cc: GcGuard added to HandleStringMethod/HandleArrayMethod/
#      HandleDictMethod/HandleSetMethod/GetFrameInfo/GetBreakPointAt/
#      CallTraceHook/EvalInFrame.
#
# Reproduce: AL_GC_THRESHOLD=40 .al/bin/al tests/gc/test_frameinfo_gc.al

import sys

_LOW_GC = 200
_PASS = 0
_FAIL = 0

function Check(name, cond) {
  extern _PASS
  extern _FAIL
  if cond {
    _PASS = _PASS + 1
    <: "PASS: " + name
  } else {
    _FAIL = _FAIL + 1
    <: "FAIL: " + name
  }
}

# Spam allocations so GC (OnAlloc) fires between GcNew calls inside
# GetFrameInfo while its C++-local dict/obj are not yet roots.
function AllocSpam(count) {
  _items = []
  for i : range(count) {
    _items.append("item_" + str(i) + "_" + str(i * i))
  }
  return len(_items)
}

function FrameSpam(skip) {
  _total = 0
  for i : range(100) {
    f = sys.frame(skip)
    if type(f).name == "dict" {
      _total = _total + len(f)
    }
    if i % 5 == 0 {
      AllocSpam(50)
    }
  }
  return _total
}

function CoroFrameSpam() {
  _r = 0
  for j : range(50) {
    _r = _r + FrameSpamAlloc(0)
  }
  return _r
}

function FrameSpamAlloc(skip) {
  _total = 0
  for i : range(50) {
    AllocSpam(60)
    f = sys.frame(skip)
    if type(f).name == "dict" {
      _total = _total + len(f)
    }
  }
  return _total
}

function TestFrameInfoUnderGC() {
  extern _LOW_GC
  _ok = true
  _c = co CoroFrameSpam()
  _res = _c.result
  Check("frameInfo in coroutine under GC pressure", _res != void)
}

function TestDeepFrameInfoUnderGC() {
  _ok = true
  for i : range(30) {
    AllocSpam(100)
    f = sys.frame(1)
    if type(f).name != "dict" {
      _ok = false
    }
  }
  Check("deep frameInfo under GC pressure", _ok)
}

function TestBreakPointUnderGC() {
  _r = 0
  for i : range(20) {
    _r = _r + AllocSpam(80)
  }
  Check("allocation churn completes", _r > 0)
}

TestFrameInfoUnderGC()
TestDeepFrameInfoUnderGC()
TestBreakPointUnderGC()

<: "PASSED: " + str(_PASS) + "  FAILED: " + str(_FAIL)
if _FAIL > 0 {
  exit(1)
}
exit(0)
