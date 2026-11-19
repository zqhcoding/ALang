#!al
# Resource quota contract (design/ai_safety_plan.md section 4): output/fs-write/
# coroutine/heap ceilings deliver the catchable BudgetExceededError (or a
# RuntimeError at the spawn site for the coroutine ceiling), and quotas work
# on ungated runs too.
import fs
import os
import safety_test_util

bin = safety_test_util.SysExec()
dir = safety_test_util.EntryDir()

# 1. Output quota: stdout flood stops with the catchable budget error.
r = os.popen(%"{bin} --max-output-bytes=3000 {dir}/quota_child_output.al 2>&1")
assert(r.find("BudgetExceededError") >= 0 && r.find("output budget") >= 0, %"output quota must fire, got: {r}")

# 2. fs write-size quota: an oversize single write is refused before any
# side effect.
r = os.popen(%"{bin} --max-fs-bytes=64 {dir}/quota_child_fs.al 2>&1")
assert(r.find("fs write size exceeds the budget") >= 0, %"fs quota must fire, got: {r}")

# 3. Coroutine ceiling: exceeding the live-coroutine ceiling throws at the
# spawn site.
r = os.popen(%"{bin} --max-coroutines=4 {dir}/quota_child_coro.al 2>&1")
assert(r.find("coroutine limit exceeded") >= 0, %"coroutine ceiling must fire, got: {r}")

# 4. Heap quota: a runaway allocation growth trips the footprint ceiling.
r = os.popen(%"{bin} --max-heap=15000000 {dir}/quota_child_heap.al 2>&1")
assert(r.find("heap budget exhausted") >= 0, %"heap quota must fire, got: {r}")

print("PASS safety quotas")
