#!al
# toggle capability flag matrix: spawn (--allow-run / --no-run / -A),
# native imports (--allow-native / --deny-native / --no-native), eval
# (--allow-eval / --no-eval precedence), and the newly exposed toggles
# (--allow-exit-handler / --allow-terminal / --allow-gc-collect).
import os
import safety_test_util

bin = safety_test_util.SysExec()
dir = safety_test_util.EntryDir()

# --- spawn ------------------------------------------------------------
r = os.popen(%"{bin} --permission {dir}/flags_probe_toggle.al spawn 2>&1")
assert(r.find("DENIED run.spawn") >= 0, %"gated spawn must default-deny, got: {r}")
r = os.popen(%"{bin} --permission --allow-run {dir}/flags_probe_toggle.al spawn 2>&1")
assert(r.find("OK") >= 0, %"allow-run must grant spawn, got: {r}")
r = os.popen(%"{bin} --permission --allow-run --no-run {dir}/flags_probe_toggle.al spawn 2>&1")
assert(r.find("DENIED run.spawn") >= 0, %"no-run must beat allow-run, got: {r}")
r = os.popen(%"{bin} -A --no-run {dir}/flags_probe_toggle.al spawn 2>&1")
assert(r.find("DENIED run.spawn") >= 0, %"no-run must beat the -A valve, got: {r}")
r = os.popen(%"{bin} -A {dir}/flags_probe_toggle.al spawn 2>&1")
assert(r.find("OK") >= 0, %"-A must grant spawn, got: {r}")

# --- native imports ----------------------------------------------------
r = os.popen(%"{bin} --permission {dir}/flags_probe_native.al 2>&1")
assert(r.find("OK") >= 0, %"the gated default behavior must allow native imports, got: {r}")
r = os.popen(%"{bin} --permission --no-native {dir}/flags_probe_native.al 2>&1")
assert(r.find("DENIED") >= 0, %"no-native must forbid imports, got: {r}")
r = os.popen(%"{bin} --permission --allow-native json {dir}/flags_probe_native.al 2>&1")
assert(r.find("OK") >= 0, %"allow-native json must whitelist the import, got: {r}")
r = os.popen(%"{bin} --permission --allow-native fs {dir}/flags_probe_native.al 2>&1")
assert(r.find("DENIED") >= 0, %"a whitelist entry for another module must not leak, got: {r}")
r = os.popen(%"{bin} --permission --deny-native json {dir}/flags_probe_native.al 2>&1")
assert(r.find("DENIED") >= 0, %"deny-native must refuse the module, got: {r}")
r = os.popen(%"{bin} --permission --allow-native json --deny-native json {dir}/flags_probe_native.al 2>&1")
assert(r.find("DENIED") >= 0, %"deny-native must win over allow-native, got: {r}")
r = os.popen(%"{bin} -A --deny-native json {dir}/flags_probe_native.al 2>&1")
assert(r.find("DENIED") >= 0, %"deny-native must beat the -A valve, got: {r}")

# --- eval ---------------------------------------------------------------
r = os.popen(%"{bin} --permission {dir}/flags_probe_toggle.al eval 2>&1")
assert(r.find("DENIED eval") >= 0, %"gated eval must default-deny, got: {r}")
r = os.popen(%"{bin} --permission --allow-eval {dir}/flags_probe_toggle.al eval 2>&1")
assert(r.find("OK") >= 0, %"allow-eval must grant eval, got: {r}")
r = os.popen(%"{bin} --permission --no-eval --allow-eval {dir}/flags_probe_toggle.al eval 2>&1")
assert(r.find("DENIED eval") >= 0, %"no-eval must beat allow-eval, got: {r}")
r = os.popen(%"{bin} -A --no-eval {dir}/flags_probe_toggle.al eval 2>&1")
assert(r.find("DENIED eval") >= 0, %"no-eval must beat the -A valve, got: {r}")

# --- signal --------------------------------------------------------------
r = os.popen(%"{bin} --permission {dir}/flags_probe_toggle.al signal 2>&1")
assert(r.find("DENIED signal") >= 0, %"gated signal must default-deny, got: {r}")
r = os.popen(%"{bin} --permission --allow-signal {dir}/flags_probe_toggle.al signal 2>&1")
assert(r.find("OK") >= 0, %"allow-signal must grant the signal door, got: {r}")
r = os.popen(%"{bin} --permission --allow-signal --no-signal {dir}/flags_probe_toggle.al signal 2>&1")
assert(r.find("DENIED signal") >= 0, %"no-signal must beat allow-signal, got: {r}")
r = os.popen(%"{bin} -A --no-signal {dir}/flags_probe_toggle.al signal 2>&1")
assert(r.find("DENIED signal") >= 0, %"no-signal must beat the -A valve, got: {r}")

# --- exit handlers (uniform default-deny behavior) -------------------------
r = os.popen(%"{bin} --permission {dir}/flags_probe_toggle.al exithandler 2>&1")
assert(r.find("DENIED exit.handler") >= 0, %"gated exit handlers must default-deny, got: {r}")
r = os.popen(%"{bin} --permission --allow-exit-handler {dir}/flags_probe_toggle.al exithandler 2>&1")
assert(r.find("OK") >= 0, %"allow-exit-handler must grant handlers, got: {r}")
r = os.popen(%"{bin} --permission --allow-exit-handler --no-exit-handler {dir}/flags_probe_toggle.al exithandler 2>&1")
assert(r.find("DENIED exit.handler") >= 0, %"no-exit-handler must beat allow-exit-handler, got: {r}")
r = os.popen(%"{bin} -A --no-exit-handler {dir}/flags_probe_toggle.al exithandler 2>&1")
assert(r.find("DENIED exit.handler") >= 0, %"no-exit-handler must beat the -A valve, got: {r}")

# --- terminal -------------------------------------------------------------
r = os.popen(%"{bin} --permission {dir}/flags_probe_toggle.al terminal 2>&1")
assert(r.find("DENIED terminal") >= 0, %"gated raw-mode access must default-deny, got: {r}")
r = os.popen(%"{bin} --permission --allow-terminal {dir}/flags_probe_toggle.al terminal 2>&1")
assert(r.find("OK") >= 0 || r.find("GATE-OK") >= 0, %"allow-terminal must pass the gate, got: {r}")
r = os.popen(%"{bin} --permission --allow-terminal --no-terminal {dir}/flags_probe_toggle.al terminal 2>&1")
assert(r.find("DENIED terminal") >= 0, %"no-terminal must beat allow-terminal, got: {r}")
r = os.popen(%"{bin} -A --no-terminal {dir}/flags_probe_toggle.al terminal 2>&1")
assert(r.find("DENIED terminal") >= 0, %"no-terminal must beat the -A valve, got: {r}")

# --- gc.collect -------------------------------------------------------------
r = os.popen(%"{bin} --permission {dir}/flags_probe_toggle.al gc 2>&1")
assert(r.find("DENIED gc.collect") >= 0, %"gated gc.collect must default-deny, got: {r}")
r = os.popen(%"{bin} --permission --allow-gc-collect {dir}/flags_probe_toggle.al gc 2>&1")
assert(r.find("OK") >= 0, %"allow-gc-collect must grant gc.collect, got: {r}")
r = os.popen(%"{bin} --permission --allow-gc-collect --no-gc-collect {dir}/flags_probe_toggle.al gc 2>&1")
assert(r.find("DENIED gc.collect") >= 0, %"no-gc-collect must beat allow-gc-collect, got: {r}")
r = os.popen(%"{bin} -A --no-gc-collect {dir}/flags_probe_toggle.al gc 2>&1")
assert(r.find("DENIED gc.collect") >= 0, %"no-gc-collect must beat the -A valve, got: {r}")

print("PASS safety toggle flags")
