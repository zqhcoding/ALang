#!al
# Regression: iterating a bare native-call-returned list while the loop body
# performs a mutating native call silently skips elements.
#
#   for n : fs.listDir(dir) {        # temporary list, nothing retains it
#     fs.remove(dir + "/" + n)       # native call in body -> skip entries
#   }
#
# Observed: of 10 directory entries only ~half are visited; retaining the
# list in a local first (control below) iterates all elements. Read-only
# native bodies (fs.isFile / os.getEnv) do NOT trigger it, pointing at a
# lifetime/ownership gap on the unrooted temporary rather than laziness.
#
# Reproduces deterministically with and without ALANG_GC_THRESHOLD=1.
# Found via LamA's response cache Clear() (agent/response_cache.al).

import fs
import os

TMP = os.getEnv("TEMP") + "/"
DIR = TMP + "alang_for_gc_repro"

function Setup(n) {
  try { fs.rmDir(DIR) } catch e { }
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
      fs.remove(DIR + "/" + n)
    }
    fs.rmDir(DIR)
  } catch e { }
}

# T1: the bug — iterate bare fs.listDir() result, remove inside the body.
# Every entry must be visited and every file deleted.
function T1() {
  Setup(10)
  count = 0
  for n : fs.listDir(DIR) {
    count = count + 1
    fs.remove(DIR + "/" + n)
  }
  remaining = fs.listDir(DIR).len
  if !(count == 10) {
    <: "FAIL: for-over-temporary skipped entries: visited " + str(count) + "/10\n"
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
    fs.remove(DIR + "/" + n)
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
<: "PASS: for-over-native-temporary GC regression\n"
