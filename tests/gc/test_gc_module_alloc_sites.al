#!al
# Guard (allocation-site tracking): with AL_GC_SITES=full the leak canary's
# island samples cross-reference the creation site as "<source>:<line>" (the
# exact `Node()` line); the sample tier (1/N) records too; the off default
# emits no site lines at all. Parent re-spawns itself with the recording
# tiers (report content is not assertable in-process).
import os
import fs
import sys

child = os.getEnv("AL_SITES_CHILD", "") == "1"

class Node {
  next = void
}

if child {
  a = Node()
  b = Node()
  a.next = b
  b.next = a
  a = 0
  b = 0
  print("sites child done")
} else {
  base = "/tmp/al_sites_test"
  if fs.exists(base) {
    fs.removeTree(base)
  }
  fs.mkDir(base, true, false)
  os.setEnv("AL_SITES_CHILD", "1")
  os.setEnv("AL_GC_MODE", "rc")
  os.setEnv("AL_GC_LEAKCANARY", "1")

  # 1. Full tier: every sample carries a resolvable source-line site.
  os.setEnv("AL_GC_SITES", "full")
  os.setEnv("AL_CRASH_DUMP_DIR", base + "/full")
  os.system(%"{sys.executable} {sys.argv[0]} > {base}/full.out 2>&1")
  rep = fs.readFile(base + "/full/alang_gc_leakcanary.log")
  assert(rep.contains("leak objects=2"), %"leak island expected:\n{rep}")
  siteLines = 0
  for ln : rep.split("\n") {
    if ln.contains("site: ") {
      assert(ln.contains(".al:"), %"site line must resolve to a source file:line: {ln}")
      siteLines = siteLines + 1
    }
  }
  assert(siteLines == 2, %"both island samples must carry a site line, got {siteLines}:\n{rep}")

  # 2. Sample tier 1/1 (every allocation): same shape as full.
  os.setEnv("AL_GC_SITES", "sample")
  os.setEnv("AL_GC_SITES_N", "1")
  os.setEnv("AL_CRASH_DUMP_DIR", base + "/sample")
  os.system(%"{sys.executable} {sys.argv[0]} > {base}/sample.out 2>&1")
  rep2 = fs.readFile(base + "/sample/alang_gc_leakcanary.log")
  assert(rep2.contains("site: ") && rep2.contains(".al:"), %"sample tier must record sites:\n{rep2}")

  # 3. Off default: no site lines anywhere in the report.
  os.setEnv("AL_GC_SITES", "off")
  os.setEnv("AL_CRASH_DUMP_DIR", base + "/off")
  os.system(%"{sys.executable} {sys.argv[0]} > {base}/off.out 2>&1")
  rep3 = fs.readFile(base + "/off/alang_gc_leakcanary.log")
  assert(rep3.contains("leak objects=2"), "off tier still reports the leak")
  assert(!rep3.contains("site: "), "off tier must emit no site lines")

  fs.removeTree(base)
  print("gc alloc sites OK")
}
