#!al
# Guard (exit leak canary): with AL_GC_LEAKCANARY=1 the teardown census
# classifies the residual heap on the normal-completion path - a mutual cycle
# island left unreclaimed (rc mode never captures candidates) lands as a
# 2-member island with zero dangling roots; a clean script reports zero
# leaks; SystemExit never arms the census; the env-off default stays silent.
# The parent re-spawns itself (the report lands in the crash dump dir, not
# assertable in-process) and inspects the captured reports.
import gc
import os
import fs
import sys

child = os.getEnv("AL_CANARY_CHILD", "")

class Node {
  next = void
}

if child == "leak" {
  # Mutual cycle, both refs dropped: rc mode frees nothing (no candidacy),
  # so the island survives to the teardown census.
  a = Node()
  b = Node()
  a.next = b
  b.next = a
  a = 0
  b = 0
  print("leak child done")
} else if child == "clean" {
  x = Node()
  y = Node()
  x.next = y
  x = 0
  y = 0
  gc.collect("full")
  print("clean child done")
} else if child == "exit" {
  z = Node()
  print("exit child done")
  sys.exit(3)
} else {
  base = "/tmp/al_canary_test"
  if fs.exists(base) {
    fs.removeTree(base)
  }
  fs.mkDir(base, true, false)

  # 1. Leaking child (pinned rc mode: the suite may run this round under
  #    cycle/full, where the teardown drain reclaims the island itself).
  os.setEnv("AL_CANARY_CHILD", "leak")
  os.setEnv("AL_GC_MODE", "rc")
  os.setEnv("AL_GC_LEAKCANARY", "1")
  os.setEnv("AL_CRASH_DUMP_DIR", base + "/leak")
  os.system(%"{sys.executable} {sys.argv[0]} > {base}/leak.out 2>&1")
  rep = fs.readFile(base + "/leak/alang_gc_leakcanary.log")
  assert(rep.contains("# alang gc leak canary v1"), "report must carry the frozen version header")
  assert(rep.contains("leak objects=2 components=1 islandMembers=2"), %"mutual cycle must census as a 2-member island:\n{rep}")
  assert(rep.contains("class=Node"), "island histogram must name the class")
  assert(rep.contains("danglingRoots=0"), %"a pure cycle island has no dangling roots:\n{rep}")

  # 2. Clean child: everything reclaimed or by-design retained.
  os.setEnv("AL_CANARY_CHILD", "clean")
  os.setEnv("AL_CRASH_DUMP_DIR", base + "/clean")
  os.system(%"{sys.executable} {sys.argv[0]} > {base}/clean.out 2>&1")
  rep2 = fs.readFile(base + "/clean/alang_gc_leakcanary.log")
  assert(rep2.contains("leak objects=0 components=0"), %"clean script must census zero leaks:\n{rep2}")

  # 3. SystemExit: the census never arms on the exit() path.
  os.setEnv("AL_CANARY_CHILD", "exit")
  os.setEnv("AL_CRASH_DUMP_DIR", base + "/exit")
  os.system(%"{sys.executable} {sys.argv[0]} > {base}/exit.out 2>&1")
  assert(!fs.exists(base + "/exit/alang_gc_leakcanary.log"), "SystemExit must not produce a canary report")

  # 4. Env off: silent.
  os.setEnv("AL_CANARY_CHILD", "leak")
  os.setEnv("AL_GC_LEAKCANARY", "0")
  os.setEnv("AL_CRASH_DUMP_DIR", base + "/off")
  os.system(%"{sys.executable} {sys.argv[0]} > {base}/off.out 2>&1")
  assert(!fs.exists(base + "/off/alang_gc_leakcanary.log"), "env-off must not produce a canary report")

  fs.removeTree(base)
  print("gc leak canary OK")
}
