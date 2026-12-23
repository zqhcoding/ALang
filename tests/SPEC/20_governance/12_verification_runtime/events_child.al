import fs
import sys
import signal
step = sys.argv[1]
out = sys.argv[2]
if step == "deny" {
  try { fs.readFile("/tmp/alang_spec_missing") } catch e : CapabilityError {}
} else if step == "budget" {
  try { fs.writeFile(out, "abcdefghij") } catch e : BudgetExceededError {}
} else if step == "exit" {
  exit(3)
} else if step == "signal" {
  try { signal.enableSignals(["SIGTERM"]) } catch e : CapabilityError {}
} else if step == "process" {
  import os
  h = os.spawnProcess("/bin/echo", [])
  h.wait()
}
