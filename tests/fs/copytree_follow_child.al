#!al
# Child fixture: one follow-mode copyTree over a directory link, so a parent
# run can observe the per-call --max-fs-bytes decision on a follow-mode copy
# (the pre-pass and the copy must stay out of each other's cycle bookkeeping).
# The fixture paths are fixed; the parent sets them up.
import fs

SRC = "/tmp/alang_ctreelinks/qsrc"
DST = "/tmp/alang_ctreelinks/qdst"
try {
  fs.copyTree(SRC, DST, followLinks=true)
  print("CHILD-OK")
} catch e : BudgetExceededError {
  print("BUDGET " + e.kind)
}
