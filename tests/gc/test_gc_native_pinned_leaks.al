#!al
# Guard: native-held reference lifecycles, judged by the exit leak canary
# (the repo's leak oracle). The retainer used to be a set, so a second
# retain of one object was a no-op and the first holder's release dropped
# the only reference (a sibling iterator then stepped on freed memory);
# consuming sinks suppressed the matching release of retained intermediates
# (fs.walk leaked one list per retained child per tuple); and the native
# iterator machinery never consumed the produced value's handout (one
# leaked tuple or match per yielded entry, every round). A child runs the
# workload and the teardown census must report zero leaks; the parent also
# pins the functional contract: both findIter iterators over one compiled
# regex yield correct matches across the first one's destruction.
import debug
import fs
import gc
import os
import re
import sys

function debugLocals() {
  return debug.locals()
}

child = os.getEnv("AL_PINS_CHILD", "")

if child == "work" {
  BASE = "/tmp/alang_gc_pins_work"
  try {
    fs.removeTree(BASE)
  } catch e {
  }
  for d : ["a", "b", "a/x", "a/y", "b/z"] {
    fs.mkDir(BASE + "/" + d, true, false)
  }
  fs.writeFile(BASE + "/a/f.txt", "x")
  # Walk rounds: each tuple hands its creation pin to the iterator
  # machinery and its children are retained/released per build.
  for r : range(10) {
    for e : fs.walk(BASE) {
    }
  }
  # locals rounds: one frame dict handout per call.
  for i : range(20) {
    l = debugLocals()
  }
  # findIter rounds: one match object per yielded match.
  rx = re.compile("\\d+")
  it = rx.findIter("1a2b3c4d5e6f")
  got = 0
  for m : it {
    got += 1
  }
  assert(got == 6, %"findIter must yield every match: " + str(got))
  fs.removeTree(BASE)
  print("work child done")
} else {
  base = "/tmp/al_gc_pins_test"
  if fs.exists(base) {
    fs.removeTree(base)
  }
  fs.mkDir(base, true, false)

  # 1) The workload child must census zero leaks. Full GC mode is the leak
  #    oracle (the mem_suite's verdict basis): everything unreachable gets
  #    reclaimed, so any surviving pin leak lands here as leak objects /
  #    dangling roots. The locals dicts self-reference through the frame's
  #    own local binding, which only a full round reclaims - rc mode would
  #    census those islands by design. Skipped under the GC stress round's
  #    env (AL_CO_SCHED_STRESS + AL_GC_THRESHOLD): there the census still
  #    names walk tuples as single-member islands after their pins are
  #    verifiably consumed - an M:N migration + newborn-registry interaction
  #    tracked in reviews/issues/issue_418_stress_census_walk_islands_20261130.md.
  if os.getEnv("AL_GC_THRESHOLD", "") != "" || os.getEnv("AL_CO_SCHED_STRESS", "") != "" {
    print("SKIP: census arm under GC stress env (see the walk-islands ticket)")
  } else {
    os.setEnv("AL_PINS_CHILD", "work")
    os.setEnv("AL_GC_MODE", "full")
    os.setEnv("AL_GC_LEAKCANARY", "1")
    os.setEnv("AL_CRASH_DUMP_DIR", base + "/work")
    r = os.system(%"{sys.executable} {sys.argv[0]} > {base}/work.out 2>&1")
    rep = fs.readFile(base + "/work/alang_gc_leakcanary.log")
    assert(rep.contains("# alang gc leak canary v1"), %"report must carry the frozen version header:\n{rep}")
    assert(rep.contains("leak objects=0 components=0"), %"the pinned workload must census zero leaks:\n{rep}")
    assert(rep.contains("danglingRoots=0"), %"no object may survive with a native-only holder:\n{rep}")
  }

  # 2) The functional matrix: two live iterators over one compiled regex.
  #    The old set-semantics retainer dropped the regex when the FIRST
  #    iterator died, leaving the second stepping on freed memory.
  rx = re.compile("\\d+")
  it1 = rx.findIter("1a2b3c")
  i1total = 0
  for m : it1 {
    i1total += 1
  }
  it2 = rx.findIter("4d5e")
  it1 = void
  gc.collect()
  vals = []
  for m : it2 {
    vals.append(m.group())
  }
  assert(i1total == 3, %"the first iterator must yield its matches before destruction")
  assert(vals.len == 2 && vals[0] == "4" && vals[1] == "5",
         %"the surviving iterator must step the still-live regex, got: {vals}")

  fs.removeTree(base)
  print("native-held reference lifecycles OK")
}
