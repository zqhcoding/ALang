#!al
# default-deny and composition matrix: the --permission baseline (everything
# default-denied except native imports), the composed agent recipe,
# the composed read-only recipes (composable and strict forms), and the
# -A escape valve (grants everything, never the --no-* unconditional denials).
import fs
import os
import safety_test_util

bin = safety_test_util.SysExec()
dir = safety_test_util.EntryDir()
roDir = dir + "/ro_probe_dir"
inFile = roDir + "/probe.txt"
outside = dir + "/safety_test_util.al"
if !fs.exists(roDir) {
  fs.mkDir(roDir)
}
fs.writeFile(inFile, "probe-content")

# --- --permission baseline: every door default-denies, imports stay open --
r = os.popen(%"{bin} --permission {dir}/flags_probe_ro.al read {inFile} 2>&1")
assert(r.find("DENIED fs.read") >= 0, %"the permission baseline must deny reads, got: {r}")
r = os.popen(%"{bin} --permission {dir}/flags_probe_ro.al write {inFile} 2>&1")
assert(r.find("DENIED fs.write") >= 0, %"the permission baseline must deny writes, got: {r}")
r = os.popen(%"{bin} --permission {dir}/flags_probe_ro.al setenv PROBE_VAR 2>&1")
assert(r.find("DENIED env.write") >= 0, %"the permission baseline must deny env writes, got: {r}")
r = os.popen(%"{bin} --permission {dir}/flags_probe_ro.al spawn 2>&1")
assert(r.find("DENIED run.spawn") >= 0, %"the permission baseline must deny spawn, got: {r}")
r = os.popen(%"{bin} --permission {dir}/flags_probe_ro.al connect 2>&1")
assert(r.find("DENIED net.connect") >= 0, %"the permission baseline must deny connects, got: {r}")
r = os.popen(%"{bin} --permission {dir}/flags_probe_ro.al eval 2>&1")
assert(r.find("DENIED eval") >= 0, %"the permission baseline must deny eval, got: {r}")
r = os.popen(%"{bin} --permission {dir}/flags_probe_toggle.al exithandler 2>&1")
assert(r.find("DENIED exit.handler") >= 0, %"the permission baseline must deny exit handlers, got: {r}")
r = os.popen(%"{bin} --permission {dir}/flags_probe_native.al 2>&1")
assert(r.find("OK") >= 0, %"the permission baseline keeps the native import door open, got: {r}")

# --- agent recipe: gate + hard wall-clock budget -------------------
r = os.popen(%"{bin} --permission --timeout-ms=600000 --timeout-hard {dir}/flags_probe_ro.al eval 2>&1")
assert(r.find("DENIED eval") >= 0, %"the agent recipe must deny eval, got: {r}")
r = os.popen(%"{bin} --permission --timeout-ms=600000 --timeout-hard {dir}/flags_probe_ro.al spawn 2>&1")
assert(r.find("DENIED run.spawn") >= 0, %"the agent recipe must deny spawn, got: {r}")
r = os.popen(%"{bin} --permission --timeout-ms=600000 --timeout-hard {dir}/flags_probe_native.al 2>&1")
assert(r.find("OK") >= 0, %"the agent recipe keeps the native import door open, got: {r}")

# --- read-only recipe (composable form): whole reads, mutations denied -----
r = os.popen(%"{bin} --permission --allow-fs-read= --allow-env-read= {dir}/flags_probe_ro.al read {outside} 2>&1")
assert(r.find("OK") >= 0, %"the read-only recipe must grant whole-fs reads, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs-read= --allow-env-read= {dir}/flags_probe_ro.al write {inFile} 2>&1")
assert(r.find("DENIED fs.write") >= 0, %"the read-only recipe must deny writes, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs-read= --allow-env-read= {dir}/flags_probe_ro.al setenv PROBE_VAR 2>&1")
assert(r.find("DENIED env.write") >= 0, %"the read-only recipe must deny env writes, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs-read= --allow-env-read= {dir}/flags_probe_ro.al spawn 2>&1")
assert(r.find("DENIED run.spawn") >= 0, %"the read-only recipe must deny spawn, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs-read= --allow-env-read= {dir}/flags_probe_ro.al connect 2>&1")
assert(r.find("DENIED net.connect") >= 0, %"the read-only recipe must deny connects, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs-read= --allow-env-read= {dir}/flags_probe_ro.al eval 2>&1")
assert(r.find("DENIED eval") >= 0, %"the read-only recipe must deny eval, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs-read= --allow-env-read= {dir}/flags_probe_native.al 2>&1")
assert(r.find("OK") >= 0, %"the read-only recipe keeps native imports available, got: {r}")

# --- read-only compositions ------------------------------------------------
r = os.popen(%"{bin} --permission --allow-fs-read= --allow-env-read= --allow-fs-write {roDir} {dir}/flags_probe_ro.al write {inFile} 2>&1")
assert(r.find("OK") >= 0, %"an explicit write grant must compose with the read-only recipe, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs-read= --allow-env-read= --allow-env-write PROBE_VAR {dir}/flags_probe_ro.al setenv PROBE_VAR 2>&1")
assert(r.find("OK") >= 0, %"an explicit env-write grant must compose, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs-read= --allow-env-read= --deny-fs {dir} {dir}/flags_probe_ro.al read {inFile} 2>&1")
assert(r.find("DENIED fs.read") >= 0, %"deny-fs must hide a subtree even from whole-fs reads, got: {r}")

# --- read-only recipe (strict form): unconditional denials override -A -----------------
r = os.popen(%"{bin} --permission --allow-fs-read= --allow-env-read= --no-fs-write --no-env-write {dir}/flags_probe_ro.al write {inFile} 2>&1")
assert(r.find("DENIED fs.write") >= 0, %"the strict form must deny writes, got: {r}")
r = os.popen(%"{bin} -A --allow-fs-read= --allow-env-read= --no-fs-write {dir}/flags_probe_ro.al write {inFile} 2>&1")
assert(r.find("DENIED fs.write") >= 0, %"the strict form must override the -A valve, got: {r}")
r = os.popen(%"{bin} -A --allow-fs-read= --allow-env-read= --no-fs-write {dir}/flags_probe_ro.al read {outside} 2>&1")
assert(r.find("OK") >= 0, %"the strict form must keep the reads working, got: {r}")

# --- -A: the valve grants everything, never the --no-* denials -------------
r = os.popen(%"{bin} -A {dir}/flags_probe_ro.al write {inFile} 2>&1")
assert(r.find("OK") >= 0, %"-A must grant writes, got: {r}")
r = os.popen(%"{bin} -A {dir}/flags_probe_ro.al eval 2>&1")
assert(r.find("OK") >= 0, %"-A must grant eval, got: {r}")
r = os.popen(%"{bin} -A --deny-fs {roDir} {dir}/flags_probe_ro.al write {inFile} 2>&1")
assert(r.find("DENIED fs.write") >= 0, %"deny-fs must beat the -A valve, got: {r}")

fs.removeTree(roDir)
print("PASS safety presets")
