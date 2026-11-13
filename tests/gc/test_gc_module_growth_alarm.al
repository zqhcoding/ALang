#!al
# Guard (steady-state growth alarm): with AL_GC_GROWTH_ALARM=on, a class whose
# live count climbs monotonically across the sliding window (10 rounds) gets
# a one-shot [GCGROWTH] line at a round boundary; the default-off gate keeps
# ordinary runs silent. Parent re-spawns itself with the gate on (the alarm
# prints to stderr, which is not assertable in-process) and inspects the
# captured output.
import os
import fs
import sys
import time

child = os.getEnv("AL_GROWTH_CHILD", "") == "1"

class Grower {
  n = 0
}

if child {
  # ~13 rounds at threshold 2000 (1000 retained instances per batch): the
  # window fills at round 10 and the alarm fires by round 11. Automatic
  # rounds are interval-paced (kMinGcIntervalMs = 100ms), so the child sleeps
  # between batches to spread the rounds past the pacing gate.
  xs = []
  batch = 0
  while batch < 26 {
    i = 0
    while i < 1000 {
      xs.append(Grower(i))
      i = i + 1
    }
    time.sleep(0.12)
    batch = batch + 1
  }
  assert(len(xs) == 26000, "child retained volume")
  print("child done")
} else {
  out = "/tmp/al_growth_alarm_out.txt"
  os.setEnv("AL_GROWTH_CHILD", "1")
  os.setEnv("AL_GC_THRESHOLD", "2000")
  os.setEnv("AL_GC_GROWTH_ALARM", "on")
  os.system(%"{sys.executable} {sys.argv[0]} > {out} 2>&1")
  txt = fs.readFile(out)
  fired = false
  for ln : txt.split("\n") {
    if ln.contains("[GCGROWTH] class=Grower") && ln.contains("delta=+") {
      fired = true
    }
  }
  assert(fired, %"no [GCGROWTH] line for Grower in captured output")
  # Default-off: a second child without the gate must print nothing.
  os.setEnv("AL_GROWTH_CHILD", "1")
  os.setEnv("AL_GC_GROWTH_ALARM", "off")
  out2 = "/tmp/al_growth_alarm_off.txt"
  os.system(%"{sys.executable} {sys.argv[0]} > {out2} 2>&1")
  txt2 = fs.readFile(out2)
  assert(!txt2.contains("[GCGROWTH]"), "alarm must stay silent when off")
  print("gc growth alarm OK")
}
