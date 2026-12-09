#!al
# Guard: governance decisions agree across entry points.
#   1. sys.exit is uncatchable in gated mode, exactly like exit() (SPEC
#      promises gated SystemExit bypasses catch); ungated runs can catch it.
#   2. --no-eval doors-open mode keeps the signal door open for protected
#      signals too (the host opened every resource door but eval), while
#      eval itself stays gated.
#   3. capability.query("native.load", mod) agrees with the real load
#      decision: a whitelist-allowed module queries true, and audit mode
#      does not emit a violation event for an allowed query.
import os
import sys
import safety_test_util

# The console's null device differs; a failed redirect would make the
# exit-code assertion read the shell's own failure.
nullDev = sys.platform == "windows" ? "> NUL 2>&1" : ">/dev/null 2>&1"

bin = safety_test_util.SysExec()
dir = safety_test_util.EntryDir()

# ---- 1. gated sys.exit bypasses catch ---------------------------------------
r = os.popen(%"{bin} --permission {dir}/governance_child_exit.al gated 2>&1")
assert(r.find("CAUGHT") < 0, %"gated sys.exit must not be catchable, got: {r}")

code = os.system(%"{bin} --permission {dir}/governance_child_exit.al gated {nullDev}")
assert(code == 3, %"gated sys.exit must terminate with its code, got {code}")

# control: ungated sys.exit stays catchable
r = os.popen(%"{bin} {dir}/governance_child_exit.al ungated 2>&1")
assert(r.find("CAUGHT") >= 0, %"ungated sys.exit must stay catchable, got: {r}")

# ---- 2. doors-open mode and the signal door ---------------------------------
# The runtime-reserved dump signals (SIGUSR1/2) are POSIX names: Windows
# knows only the console subset, so the reserved-refusal arm is POSIX.
r = os.popen(%"{bin} --no-eval {dir}/governance_child_signals.al 2>&1")
if sys.platform != "windows" {
  assert(r.find("USR1-REFUSED-RESERVED") >= 0,
         %"the runtime-reserved dump signals must refuse enable even in doors-open mode, got: {r}")
}
assert(r.find("TERM-OK") >= 0 || (sys.platform == "windows" && r.find("TERM-SKIP-WINDOWS") >= 0),
       %"doors-open mode must allow protected termination signals, got: {r}")
assert(r.find("EVAL-DENIED") >= 0, %"doors-open mode must keep eval gated, got: {r}")

# ---- 3. native.load query agrees with the loader ----------------------------
r = os.popen(%"{bin} --permission --allow-native mymod --allow-native capability {dir}/governance_child_native.al 2>&1")
assert(r.find("ALLOWED-MYMOD") >= 0, %"whitelisted module must query allowed, got: {r}")
assert(r.find("DENIED-OTHER") >= 0, %"non-whitelisted module must query denied, got: {r}")

# audit mode: an allowed query emits no violation event
r = os.popen(%"{bin} --permission-audit --allow-native mymod --allow-native capability {dir}/governance_child_native.al 2>&1")
assert(r.find("ALLOWED-MYMOD") >= 0, %"audit mode must keep the allowed query allowed, got: {r}")
assert(r.find('"capability":"native.load"') < 0, %"an allowed native.load query must not emit an audit event, got: {r}")

print("PASS safety governance consistency")
