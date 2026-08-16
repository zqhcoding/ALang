#!al
# Blue-team GC test: coroutine HeapFrame GC safety under forced GC.
# HeapFrame (GcType_Coroutine) holds a full saved call stack; GcMarkRoots
# traces readyQueue_/stdinBlockedCoros_ and TraceObject(GcType_HeapFrame)
# walks hf->stack. Coroutines yield (HeapFrames save their stack), GC fires
# on every allocation, then the coroutine resumes from the saved stack —
# captured locals/args must stay live. ALANG_GC_THRESHOLD=1.

function AllocChurn(n) {
  junk = []
  for i : range(n) {
    junk.append({})
  }
  return junk.len
}

function Worker(n, tag) {
  class Item {
    id = 0
    tag = ""
  }
  total = 0
  for i : range(n) {
    it = Item()
    it.id = i
    it.tag = tag + "-" + str(i)
    total = total + it.id
    if i % 3 == 0 {
      yield
    }
  }
  return total
}

# Create workers; they are scheduled automatically and yield periodically,
# so their HeapFrames (with saved stacks holding Items) sit on the ready
# queue while the main coroutine churns allocations -> GC fires on every
# GcNew. Reading .result blocks until each worker finishes.
c1 = co Worker(50, "alpha")
c2 = co Worker(50, "beta")
c3 = co Worker(80, "gamma")

r1 = c1.result
r2 = c2.result
r3 = c3.result

if !(r1 == 1225 && r2 == 1225) {
  <: "FAIL: coroutine results corrupted: " + str(r1) + " / " + str(r2) + "\n"
  exit(1)
}
# sum(0..79) = 80*79/2 = 3160
if !(r3 == 3160) {
  <: "FAIL: gamma result corrupted: " + str(r3) + "\n"
  exit(1)
}

<: "PASS: coroutine HeapFrames survive GC\n"
exit(0)