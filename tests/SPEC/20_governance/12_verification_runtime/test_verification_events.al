#!al
# Structured events carry the versioned schema fields (type, phase, time,
# error code, source location, session, pid) on denial, budget, forced exit,
# protected signal and process paths.
import os
import sys
import fs
import json
import gov_util

if sys.platform == "windows" {
  <: "SKIP: verification events on Windows"
} else {
  bin = gov_util.SysExec()
  dir = gov_util.EntryDir()
  scratch = os.mkTmpDir()
  child = scratch + "/events_child.al"
  out = scratch + "/probe.txt"
  fs.writeFile(child,
               "import fs\nimport sys\nimport signal\nstep = sys.argv[1]\nout = sys.argv[2]\n" +
               "if step == \"deny\" {\n" +
               "  try { fs.readFile(\"/tmp/alang_spec_missing\") } catch e : CapabilityError {}\n" +
               "} else if step == \"budget\" {\n" +
               "  try { fs.writeFile(out, \"abcdefghij\") } catch e : BudgetExceededError {}\n" +
               "} else if step == \"exit\" {\n" +
               "  exit(3)\n" +
               "} else if step == \"signal\" {\n" +
               "  try { signal.enableSignals([\"SIGTERM\"]) } catch e : CapabilityError {}\n" +
               "} else if step == \"process\" {\n" +
               "  import os\n" +
               "  h = os.spawnProcess(\"/bin/echo\", [])\n" +
               "  h.wait()\n" +
               "}\n")

  function Run(step, extra) {
    return os.popen(%"{bin} {extra} --event-fd=1 {child} {step} {out} 2>/dev/null")
  }

  function HasEvent(text, typeName) {
    for line : text.split("\n") {
      if line.find("\"type\":\"" + typeName + "\"") >= 0 {
        ev = json.parse(line)
        assert(ev.schemaVersion == 1, "schemaVersion missing: " + line)
        assert(ev.phase != void, "phase missing: " + line)
        assert(ev.sessionId != void, "sessionId missing: " + line)
        assert(ev.errorCode != void && ev.errorCode != "", "errorCode missing: " + line)
        assert(ev.pid > 0, "pid missing: " + line)
        return true
      }
    }
    return false
  }

  deny = Run("deny", "--permission")
  assert(HasEvent(deny, "capability_denied"), "capability_denied missing: " + deny)
  assert(deny.find("\"file\":") >= 0, "source file missing: " + deny)
  budget = Run("budget", "--max-fs-bytes=2")
  assert(HasEvent(budget, "budget_exceeded"), "budget_exceeded missing: " + budget)
  forced = Run("exit", "--permission --allow-gc-collect")
  assert(HasEvent(forced, "exit_forced"), "exit_forced missing: " + forced)
  sig = Run("signal", "--permission --allow-signal")
  assert(HasEvent(sig, "signal_protected"), "signal_protected missing: " + sig)
  proc = Run("process", "")
  assert(HasEvent(proc, "process_spawn"), "process_spawn missing: " + proc)
  assert(HasEvent(proc, "process_exit"), "process_exit missing: " + proc)

  fs.removeTree(scratch)
  <: "PASS: verification events"
}
