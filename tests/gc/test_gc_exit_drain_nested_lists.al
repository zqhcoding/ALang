#!al
# Guard: the exit drain of the deferred data-child releases runs to a fixed
# point. Destroying a container defers the release of its list data to a
# later drain, so a nested list that becomes garbage at exit needs one drain
# pass per nesting level. A single pass used to leave every deeper level
# alive with a dangling pin, and the exit leak census reported each one as a
# leaked island. A child builds deep nested lists, drops one halfway through
# the run and keeps the other until exit; the census must report zero leaks.
import fs
import os
import sys

function Nest(d) {
  if d == 0 {
    return [1]
  }
  return [Nest(d - 1)]
}

child = os.getEnv("AL_EXIT_DRAIN_CHILD", "")

if child == "work" {
  depth = 40
  dropped = Nest(depth)
  dropped = void
  kept = Nest(depth)
  assert(kept.len == 1, "the nested list must hold one inner list")
  print("work child done")
} else {
  base = "/tmp/al_gc_exit_drain_test"
  if fs.exists(base) {
    fs.removeTree(base)
  }
  fs.mkDir(base, true, false)
  os.setEnv("AL_EXIT_DRAIN_CHILD", "work")
  os.setEnv("AL_GC_LEAKCANARY", "1")
  os.setEnv("AL_CRASH_DUMP_DIR", base + "/work")
  r = os.system(%"{sys.executable} {sys.argv[0]} > {base}/work.out 2>&1")
  out = fs.readFile(base + "/work.out")
  assert(out.contains("work child done"), %"the workload child must run to completion:\n{out}")
  rep = fs.readFile(base + "/work/alang_gc_leakcanary.log")
  assert(rep.contains("# alang gc leak canary v1"), %"report must carry the frozen version header:\n{rep}")
  assert(rep.contains("leak objects=0 components=0"), %"the exit drain must release every nested level:\n{rep}")
  assert(rep.contains("danglingRoots=0"), %"no container may survive with a dangling data pin:\n{rep}")
  fs.removeTree(base)
  print("exit drain fixed point OK")
}
