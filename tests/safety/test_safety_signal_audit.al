#!al
# Audit mode downgrades signal-gate denials to the structured stderr event
# line and lets the operation proceed -- including the protected
# termination/forensics signals. Non-audit gated runs still refuse them.
import os
import safety_test_util

bin = safety_test_util.SysExec()
dir = safety_test_util.EntryDir()

child = dir + "/signal_audit_child.al"

# 1) Gated WITHOUT audit: an ordinary signal needs --allow-signal.
r = os.popen(%"{bin} --permission {child} SIGHUP 2>&1")
assert(r.find("CapabilityError") >= 0, %"gated enable without grant must deny, got: {r}")

# 2) Gated WITH audit: the ordinary signal proceeds and one audit line lands
#    on stderr naming the signal capability and resource.
r = os.popen(%"{bin} --permission --permission-audit {child} SIGHUP 2>&1")
assert(r.find("ENABLED") >= 0, %"audit mode must not deny, got: {r}")
assert(r.find("[CAPABILITY-AUDIT]") >= 0, %"audit line missing, got: {r}")
assert(r.find("\"capability\":\"signal\"") >= 0 && r.find("\"resource\":\"SIGHUP\"") >= 0,
       %"audit line must name the signal capability and resource, got: {r}")

# 3) Gated WITH audit: even a protected kill-switch signal proceeds and logs.
r = os.popen(%"{bin} --permission --permission-audit {child} SIGUSR2 2>&1")
assert(r.find("ENABLED") >= 0, %"audit mode must not deny a protected signal, got: {r}")
assert(r.find("\"capability\":\"signal\"") >= 0 && r.find("\"resource\":\"SIGUSR2\"") >= 0,
       %"protected signal audit line must name the resource, got: {r}")

# 4) Gated WITHOUT audit: the protected signal is still refused, even with
#    --allow-signal (the kill switch is structural, audit does not apply).
r = os.popen(%"{bin} --permission --allow-signal {child} SIGUSR2 2>&1")
assert(r.find("protected") >= 0, %"non-audit gated run must still refuse a protected signal, got: {r}")

<: "PASS: signal gate honors audit mode"
