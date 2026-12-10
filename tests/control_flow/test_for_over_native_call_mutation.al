#!al
# Regression: iterating a bare native-call-returned list while the loop body
# performs a mutating native call silently skipped elements.
#
#   for n : fs.listDir(dir) {        # iterator expression
#     fs.removeFile(dir + "/" + n)    # native call in body -> skipped entries
#   }
#
# Root cause (compiler, not GC): CompileFor inlined the iterator expression
# twice per iteration — once for `idx < <expr>.len` in the condition and once
# for `<expr>[idx]` in the element load. With a mutating body each fresh
# fs.listDir() returned a shrinking list, so indexing the NEW list at position
# idx skipped entries (10 files -> exactly 5 visited: idx advances +1 while
# len shrinks -1, meeting at N/2). Retaining the list in a local first worked
# because Name iterators load the same object; read-only bodies worked because
# re-calling returned identical content. The VM operand stack is GC-rooted
# (gc.cc traces HeapFrame stacks), so this was never a lifetime/ownership gap.
#
# Fix: evaluate the iterator expression once into hidden local
# __for_iter_<seq>_<elem> before the loop; condition and element load use it.
# Pure-language guards for the same semantics: test_for_iter_eval_once.al.
# Reproduces deterministically with and without AL_GC_THRESHOLD=1 (pinned
# via .env: GC churns every allocation while the hidden temp must stay alive).
# Found via LamA's response cache Clear() (agent/response_cache.al).

import fs
import os
import sys

TMP = void
TMP = void

if sys.platform == "windows" {
  TMP = os.getEnv("TEMP") + "/"
} else {
  TMP = "/tmp/"
}
DIR = TMP + "alang_for_iter_repro"

function Setup(n) {
  try { fs.removeTree(DIR) } catch e { }
  fs.mkDir(DIR)
  i = 0
  while i < n {
    fs.writeFile(DIR + "/f" + str(i) + ".txt", "x")
    i = i + 1
  }
}

function Cleanup() {
  try {
    lst = fs.listDir(DIR)
    for n : lst {
      fs.removeFile(DIR + "/" + n)
    }
    fs.removeDir(DIR)
  } catch e { }
}

# T1: the regression — iterate bare fs.listDir() result, remove inside the
# body. Every entry must be visited and every file deleted.
function T1() {
  Setup(10)
  count = 0
  for n : fs.listDir(DIR) {
    count = count + 1
    fs.removeFile(DIR + "/" + n)
  }
  remaining = fs.listDir(DIR).len
  if !(count == 10) {
    <: "FAIL: for-over-native-call skipped entries: visited " + str(count) + "/10\n"
    exit(1)
  }
  if !(remaining == 0) {
    <: "FAIL: files left behind after remove loop: " + str(remaining) + "\n"
    exit(1)
  }
}

# T2: control — same loop but retain the list in a local first.
# Guards against a fix that breaks normal retained-list iteration.
function T2() {
  Setup(10)
  lst = fs.listDir(DIR)
  count = 0
  for n : lst {
    count = count + 1
    fs.removeFile(DIR + "/" + n)
  }
  if !(count == 10) {
    <: "FAIL: retained-list control visited " + str(count) + "/10\n"
    exit(1)
  }
  if !(fs.listDir(DIR).len == 0) {
    <: "FAIL: retained-list control left files behind\n"
    exit(1)
  }
}

T1()
T2()
Cleanup()
<: "PASS: for-over-native-call mutation regression\n"
