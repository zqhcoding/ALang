#!al
# Runtime governance contract (capability module): quota ceilings, the
# wall-clock deadline, and the slice budget are lowerable mid-run, effective
# immediately (also on ungated runs), and widening is always rejected.
import os
import safety_test_util

bin = safety_test_util.SysExec()
dir = safety_test_util.EntryDir()

# 1. Heap ceiling lowered at runtime on an ungated run fires at the cadence.
r = os.popen(%"{bin} {dir}/tuning_child_heap.al 2>&1")
assert(r.find("caught kind=heap") >= 0, %"runtime heap quota must fire, got: {r}")

# 2. fs write-size quota lowered at runtime refuses the oversize write
# without leaving a file behind.
r = os.popen(%"{bin} {dir}/tuning_child_fs.al 2>&1")
assert(r.find("caught kind=fs") >= 0 && r.find("FS-LOWERED") >= 0, %"runtime fs quota must fire, got: {r}")

# 3. Output quota lowered at runtime stops the stdout flood.
r = os.popen(%"{bin} {dir}/tuning_child_output.al 2>&1")
assert(r.find("caught kind=output") >= 0, %"runtime output quota must fire, got: {r}")

# 4. Coroutine ceiling lowered at runtime fires at the spawn site.
r = os.popen(%"{bin} {dir}/tuning_child_coro.al 2>&1")
assert(r.find("coroutine limit exceeded") >= 0, %"runtime coroutine ceiling must fire, got: {r}")

# 5. Narrow-only rule: raising, repeating, and unknown kinds throw.
r = os.popen(%"{bin} {dir}/tuning_child_raise.al 2>&1")
assert(r.find("OK-RAISE-REJECTED") >= 0, %"narrow-only rule must hold, got: {r}")

# 6. shortenTimeout re-arms an armed host budget earlier.
r = os.popen(%"{bin} --timeout-ms=60000 {dir}/tuning_child_shorten.al 2>&1")
assert(r.find("caught kind=time") >= 0 && r.find("SHORTENED") >= 0,
       %"shortened armed budget must fire promptly, got: {r}")

# 7. shortenTimeout arms a self-imposed budget when the host set none.
r = os.popen(%"{bin} {dir}/tuning_child_shorten.al 2>&1")
assert(r.find("caught kind=time") >= 0 && r.find("SHORTENED") >= 0,
       %"self-imposed budget must fire promptly, got: {r}")

# 8. Slice budget lowers, rejects widening, and the scheduler stays healthy.
r = os.popen(%"{bin} {dir}/tuning_child_slice.al 2>&1")
assert(r.find("OK-SLICE-BUDGET") >= 0, %"slice budget lowering must apply, got: {r}")

print("PASS safety runtime tuning")
