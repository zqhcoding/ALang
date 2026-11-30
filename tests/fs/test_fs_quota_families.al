#!al
# The per-call --max-fs-bytes quota covers EVERY fs content write, enforced
# by the fs module right before each side effect: the namespace write family,
# copyFile (source size), copyTree (whole-tree total, pre-checked before the
# destination exists), handle write/writeBytes, and growing truncate. Equal
# to the ceiling passes; runtime narrowing via capability.setQuota takes
# effect on the next call.
import fs
import os
import sys
import path

bin = sys.executable
dir = path.dirName(sys.argv[0])

child = dir + "/quota_family_child.al"
BIG = "/tmp/alang_quota_big.bin"
TREE = "/tmp/alang_quota_tree"
DST = "/tmp/alang_quota_dst.bin"
DST2 = "/tmp/alang_quota_tree_copy"
HANDLE = "/tmp/alang_quota_handle.txt"

function Cleanup() {
  for p : [BIG, DST, HANDLE] {
    if fs.exists(p) && !fs.isDir(p) {
      fs.removeFile(p)
    }
  }
  for d : [TREE, DST2] {
    if fs.exists(d) {
      fs.removeTree(d)
    }
  }
}

# Fixture: a 5-byte file, a 6-byte tree (3 + 3).
Cleanup()
fs.writeFile(BIG, "12345")
fs.mkDir(TREE + "/sub", true, false)
fs.writeFile(TREE + "/a.bin", "aaa")
fs.writeFile(TREE + "/sub/b.bin", "bbb")

# 1) Every write family rejects over-budget BEFORE the side effect (budget 4
#    < the 5-byte payload / 6-byte tree).
over = {
  "writeFile": DST,
  "writeBytes": DST,
  "copyFile": DST,
  "handleWrite": HANDLE,
  "handleWriteBytes": HANDLE
}
for op : ["writeFile", "writeBytes", "appendFile", "copyFile", "handleWrite", "handleWriteBytes"] {
  r = os.popen(%"{bin} --max-fs-bytes=4 {child} {op} 2>&1")
  assert(r.find("BUDGET fs") >= 0, %"{op} over budget must throw BudgetExceededError(kind fs), got: {r}")
  if op == "appendFile" {
    assert(fs.readFile(BIG) == "12345", "the rejected append must not touch the file")
  } else if op == "handleWrite" || op == "handleWriteBytes" {
    # The handle quota fires on the write, AFTER the open created the file:
    # the target may exist but must carry zero bytes.
    body = fs.readBytes(HANDLE)
    assert(body.len == 0, %"{op} rejection must leave no written bytes at {HANDLE}")
  } else {
    untouched = over[op]
    assert(!fs.exists(untouched), %"{op} rejection must leave no target file at {untouched}")
  }
}
r = os.popen(%"{bin} --max-fs-bytes=4 {child} copyTree 2>&1")
assert(r.find("BUDGET fs") >= 0, %"copyTree over budget must throw BudgetExceededError, got: {r}")
assert(!fs.exists(DST2), "the rejected copyTree must not create the destination")
r = os.popen(%"{bin} --max-fs-bytes=4 {child} handleTruncate 2>&1")
assert(r.find("BUDGET fs") >= 0, %"a growing truncate over budget must throw, got: {r}")
assert(fs.exists(HANDLE) && fs.size(HANDLE) == 0, "the rejected truncate must leave the file empty on disk")

# 2) Equal-to-ceiling calls pass (the ceiling is inclusive).
r = os.popen(%"{bin} --max-fs-bytes=5 {child} writeFile 2>&1")
assert(r.find("OK") >= 0, %"a 5-byte write under a 5-byte ceiling must pass, got: {r}")
r = os.popen(%"{bin} --max-fs-bytes=6 {child} copyTree 2>&1")
assert(r.find("OK") >= 0 && fs.readFile(DST2 + "/sub/b.bin") == "bbb",
       %"a 6-byte tree under a 6-byte ceiling must copy fully, got: {r}")
r = os.popen(%"{bin} --max-fs-bytes=200 {child} handleTruncate 2>&1")
assert(r.find("OK") >= 0 && fs.size(HANDLE) == 99, %"the growth under the ceiling must truncate, got: {r}")

# 3) Runtime narrowing: capability.setQuota lowers the ceiling and the NEXT
#    call is judged against it.
r = os.popen(%"{bin} --max-fs-bytes=100 {child} runtimeNarrow 2>&1")
assert(r.find("BUDGET fs") >= 0, %"the narrowed ceiling must reject the next write, got: {r}")

Cleanup()

<: "PASS: fs write quota families"
