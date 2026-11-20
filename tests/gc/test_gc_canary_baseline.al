#!al
# Guard (canary fingerprint gate): the exit leak canary's report for a fixed
# deterministic workload is itself deterministic. The stable fields (the
# version header, heap/leak totals, island shapes, class histograms and the
# creation-site lines - paths normalized to repo-relative) are diffed against
# the committed baseline tests/gc/baselines/canary_fingerprint.txt on every
# run; a format drift, a reclamation regression or a retention change breaks
# the fingerprint. Pointer-bearing and rc-bearing lines are excluded (ASLR).
# REGEN=1 rewrites the baseline (after a deliberate, reviewed behavior
# change only).
import gc
import os
import fs
import sys

child = os.getEnv("AL_FINGERPRINT_CHILD", "") == "1"
regen = os.getEnv("REGEN", "") == "1"

class Node {
  next = void
}

if child {
  # Fixed workload: 5 survivors + one two-member island + plain garbage.
  keep = []
  i = 0
  while i < 5 {
    keep.append(Node(i))
    i = i + 1
  }
  a = Node()
  b = Node()
  a.next = b
  b.next = a
  a = 0
  b = 0
  junk = Node(99)
  junk = 0
  print("fingerprint child done")
} else {
  here = sys.argv[0]
  base = "/tmp/al_fingerprint"
  if fs.exists(base) {
    fs.removeTree(base)
  }
  fs.mkDir(base, true, false)
  os.setEnv("AL_FINGERPRINT_CHILD", "1")
  # Pin the full child env: the suite's stress round would otherwise leak
  # chaos scheduling / a tiny threshold into the child and shift the
  # reclamation timing the fingerprint keys on.
  os.setEnv("AL_GC_MODE", "rc")
  os.setEnv("AL_GC_LEAKCANARY", "1")
  os.setEnv("AL_GC_SITES", "full")
  os.setEnv("AL_GC_THRESHOLD", "5000")
  os.setEnv("AL_CO_SCHED_STRESS", "off")
  os.setEnv("AL_CO_MN", "0")
  os.setEnv("AL_CRASH_DUMP_DIR", base)
  os.system(%"{sys.executable} {here} > {base}/out.txt 2>&1")
  rep = fs.readFile(base + "/alang_gc_leakcanary.log")

  # Extract the stable lines: drop pointer/rc-bearing sample lines and the
  # stderr-echo noise; normalize absolute repo paths to repo-relative.
  repoDir = here[0:len(here) - len("tests/gc/test_gc_canary_baseline.al")]
  fingerprint = []
  for ln : rep.split("\n") {
    ln = ln.replace(chr(13), "")  # Windows-side text mode yields CRLF; chr(13) avoids a new interned literal that would shift the fingerprint
    if ln.startsWith("sample h=") || ln.startsWith("native-held site=") {
      continue
    }
    if ln.startsWith("# alang gc leak canary") || ln.startsWith("heap ") || ln.startsWith("leak ") ||
       ln.startsWith("island rank=") || ln.startsWith("  hist ") || ln.startsWith("    site:") {
      if ln.contains(repoDir) {
        ln = ln.replace(repoDir, "")
      }
      ln = ln.replace(chr(92), chr(47))  # Windows site paths use backslashes; the baseline is slash-normalized
      fingerprint.append(ln)
    }
  }
  assert(len(fingerprint) >= 5, %"fingerprint extraction too small: {fingerprint}")

  baselinePath = repoDir + "tests/gc/baselines/canary_fingerprint.txt"
  if regen {
    text = ""
    for ln : fingerprint {
      text = text + ln + "\n"
    }
    fs.writeFile(baselinePath, text)
    print("fingerprint baseline regenerated")
  } else {
    baselineText = fs.readFile(baselinePath)
    baseline = []
    for ln : baselineText.split("\n") {
      if ln != "" {
        baseline.append(ln)
      }
    }
    assert(len(baseline) == len(fingerprint),
           %"fingerprint line count drifted: baseline={len(baseline)} got={len(fingerprint)}\n{rep}")
    i = 0
    while i < len(baseline) {
      assert(baseline[i] == fingerprint[i],
             %"fingerprint line {i} drifted:\n  want: {baseline[i]}\n  got:  {fingerprint[i]}")
      i = i + 1
    }
  }
  fs.removeTree(base)
  print("gc canary fingerprint OK")
}
