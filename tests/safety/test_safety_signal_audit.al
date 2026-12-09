#!al
# Audit mode downgrades signal-gate denials to the structured stderr event
# line and lets the operation proceed -- including the protected
# termination/forensics signals. Non-audit gated runs still refuse them.
# POSIX-shaped contracts: Windows consoles know only the console subset
# (SIGHUP/SIGQUIT are unknown names there).
import os
import sys
import safety_test_util

bin = safety_test_util.SysExec()
dir = safety_test_util.EntryDir()

if sys.platform == "windows" {
  print("SKIP: the signal audit family is POSIX-signal shaped\n")
  exit(0)
}

child = dir + "/signal_audit_child.al"

# One structured event line per violation: count the audit markers in the
# child output.
function CountAuditLines(r) {
  n = 0
  marker = "[CAPABILITY-AUDIT]"
  pos = r.find(marker)
  while pos >= 0 {
    n += 1
    pos = r.find(marker, pos + marker.len)
  }
  return n
}

# 1) Gated WITHOUT audit: an ordinary signal needs --allow-signal.
r = os.popen(%"{bin} --permission {child} SIGHUP 2>&1")
assert(r.find("CapabilityError") >= 0, %"gated enable without grant must deny, got: {r}")

# 2) Gated WITH audit: the ordinary signal proceeds and EXACTLY ONE audit
#    line lands on stderr naming the signal capability and the signal as the
#    resource (the per-name module layer records it; no extra function-name
#    line).
r = os.popen(%"{bin} --permission --permission-audit {child} SIGHUP 2>&1")
assert(r.find("ENABLED") >= 0, %"audit mode must not deny, got: {r}")
assert(CountAuditLines(r) == 1, %"one audit event per violation expected, got: {r}")
assert(r.find("\"capability\":\"signal\"") >= 0 && r.find("\"resource\":\"SIGHUP\"") >= 0,
       %"audit line must name the signal capability and resource, got: {r}")

# 3) Gated WITH audit: even a protected kill-switch signal proceeds and logs
#    exactly one line.
r = os.popen(%"{bin} --permission --permission-audit {child} SIGQUIT 2>&1")
assert(r.find("ENABLED") >= 0, %"audit mode must not deny a protected signal, got: {r}")
assert(CountAuditLines(r) == 1, %"one audit event per violation expected, got: {r}")
assert(r.find("\"capability\":\"signal\"") >= 0 && r.find("\"resource\":\"SIGQUIT\"") >= 0,
       %"protected signal audit line must name the resource, got: {r}")

# 4) Gated WITHOUT audit: the protected signal is still refused, even with
#    --allow-signal (the kill switch is structural, audit does not apply).
r = os.popen(%"{bin} --permission --allow-signal {child} SIGQUIT 2>&1")
assert(r.find("protected") >= 0, %"non-audit gated run must still refuse a protected signal, got: {r}")

# 5) Gated WITH audit, two signals in one call: exactly two event lines, one
#    per signal name (the per-name resource granularity).
r = os.popen(%"{bin} --permission --permission-audit {child} SIGHUP,SIGQUIT 2>&1")
assert(r.find("ENABLED") >= 0, %"audit mode must not deny either signal, got: {r}")
assert(CountAuditLines(r) == 2, %"one audit event per signal expected, got: {r}")
assert(r.find("\"resource\":\"SIGHUP\"") >= 0 && r.find("\"resource\":\"SIGQUIT\"") >= 0,
       %"each signal must get its own audit line, got: {r}")

<: "PASS: signal gate honors audit mode"
