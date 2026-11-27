#!al
# Child fixture: one fs write-family operation chosen by argv, so a parent
# run can observe the per-call --max-fs-bytes decision across every write
# shape (namespace writes, copies, handle writes, truncate growth). The
# fixture paths are fixed; the parent sets them up.
import fs
import sys
import capability

BIG = "/tmp/alang_quota_big.bin"
DST = "/tmp/alang_quota_dst.bin"
TREE = "/tmp/alang_quota_tree"
DST2 = "/tmp/alang_quota_tree_copy"
HANDLE = "/tmp/alang_quota_handle.txt"

op = sys.argv[1]
try {
  if op == "writeFile" {
    fs.writeFile(DST, "12345")
  } else if op == "writeBytes" {
    fs.writeBytes(DST, b"12345")
  } else if op == "appendFile" {
    fs.appendFile(BIG, "12345")
  } else if op == "copyFile" {
    fs.copyFile(BIG, DST)
  } else if op == "copyTree" {
    fs.copyTree(TREE, DST2)
  } else if op == "handleWrite" {
    f = fs.open(HANDLE, "w")
    f.write("12345")
    f.close()
  } else if op == "handleWriteBytes" {
    f = fs.open(HANDLE, "wb")
    f.writeBytes(b"12345")
    f.close()
  } else if op == "handleTruncate" {
    f = fs.open(HANDLE, "r+")
    f.truncate(99)
    f.close()
  } else if op == "runtimeNarrow" {
    f = fs.open(HANDLE, "w")
    f.write("123")
    f.close()
    capability.setQuota("fs", 2)
    f = fs.open(HANDLE, "a")
    f.write("123")
    f.close()
  } else {
    print("ERR UnknownOp")
    sys.exit(2)
  }
  print("OK")
} catch e : BudgetExceededError {
  print("BUDGET " + e.kind)
}
