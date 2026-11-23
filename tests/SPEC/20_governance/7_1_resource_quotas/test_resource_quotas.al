#!al
# the four --max-* quotas deliver catchable BudgetExceededError family
# errors on ungated runs too (the coroutine ceiling included).
import os
import time
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()

r = os.popen(%"{bin} --max-output-bytes=3000 {dir}/quota_child_output.al 2>&1")
assert(r.find("output budget") >= 0, %"output quota must fire, got: {r}")
r = os.popen(%"{bin} --max-fs-bytes=64 {dir}/quota_child_fs.al 2>&1")
assert(r.find("fs write size exceeds the budget") >= 0, %"fs quota must fire, got: {r}")
r = os.popen(%"{bin} --max-coroutines=4 {dir}/quota_child_coro.al 2>&1")
assert(r.find("coroutine limit exceeded") >= 0, %"coroutine ceiling must fire, got: {r}")
assert(r.find("BudgetExceededError") >= 0, %"coroutine ceiling must deliver the budget error family, got: {r}")
r = os.popen(%"{bin} --max-heap=15000000 {dir}/quota_child_heap.al 2>&1")
assert(r.find("heap budget exhausted") >= 0, %"heap quota must fire, got: {r}")
<: "PASS: resource quotas"
