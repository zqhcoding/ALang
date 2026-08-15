# Regression test for the 2026-08-14 lama segfault
# (crash report al-2026-08-14-140711.ips: SIGSEGV in SlabAllocator::Alloc from
# GcNew<Object> inside GetFrameInfo -- slab freelist corruption).
#
# Root cause: GcMarkRoots only traces open upvalues on the VM's openUpvalues_
# chain. Once a closure's capturing frame returns, its upvalues close and are
# removed from that chain, so captured non-string GC objects (Dict/Array/Object)
# become invisible to marking. The sweep frees them regardless of refcount
# (refcount only protects strings), leaving the closure with dangling
# references -> use-after-free -> double-free -> freelist corruption that
# surfaces at the next allocation.
#
# Fix: GcCollector::TraceSlot now traces the upvalues of every callable slot
# (closed upvalues via heapValue, open ones via *stackPtr), with a
# traceInProgress guard against closure upvalue cycles. CallableExt/LangFuncRef
# carry upvalueCount so the GC knows how many upvalues to walk.
#
# Reproduce (pre-fix): the churn below forces at least one collection while the
# closures still reference their captured objects; the captured dict/array/class
# instance get swept and the asserts fail (e.g. "dict key not found: data").
# Repro is also reproducible with a low threshold: ALANG_GC_THRESHOLD=100.

function MakeCapture(obj) {
  function Inner() { return obj }
  return Inner
}

function BuildDict() {
  d = {"data": "keep-me", "n": 42}
  return MakeCapture(d)
}

function BuildArray() {
  a = [1, 2, 3]
  return MakeCapture(a)
}

function BuildBox() {
  class Box {
    value = 0
  }
  b = Box()
  b.value = 7
  return MakeCapture(b)
}

fd = BuildDict()
fa = BuildArray()
fb = BuildBox()

function ChurnAlloc(n) {
  junk = []
  for i : range(n) {
    junk.append({})
    if i % 5000 == 0 {
      junk = []
    }
  }
}

# Force at least one collection while the closures still reference their
# captured objects (initial GC threshold is 100000 allocations).
ChurnAlloc(600000)

d = fd()
assert(d["data"] == "keep-me")
assert(d["n"] == 42)
a = fa()
assert(a[0] == 1 && a[2] == 3)
b = fb()
assert(b.value == 7)

<: "PASS: closure upvalue captures survive GC"
exit(0)