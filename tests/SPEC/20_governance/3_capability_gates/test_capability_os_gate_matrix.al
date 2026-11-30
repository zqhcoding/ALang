#!al
# Gate matrix for the os module's side-effecting interfaces: environment
# writes need env.write (per-name), environment reads need env.read
# (per-name), chDir/chmod are fs.write on the judged path, and the process
# family (system/popen/popenBytes/spawn/kill) is the run.spawn toggle where
# --no-run wins over any grant. POSIX only (the spawn family runs `true`).
import fs
import os
import sys
import gov_util

assert(sys.platform != "windows", "the os gate matrix runs POSIX children")

bin = gov_util.SysExec()
dir = gov_util.EntryDir()
child = dir + "/gate_sidefx_child.al"
FX = "/tmp/alang_gate_fx"
VAR = "ALANG_GATE_FX_VAR"

try {
  fs.removeTree(FX)
} catch e {
  # absent fixtures: nothing to clean
}
fs.mkDir(FX, true, false)
fs.writeFile(FX + "/ch.txt", "x")

function Run(flags, op) {
  return os.popen(%"{bin} {flags} {child} {op} 2>&1")
}

# 1) Environment writes: denied without env.write for the exact name,
#    granted by the exact name, denied for a differently-named grant.
r = Run("--permission", "os.setEnv")
assert(r.find("DENIED env.write") >= 0, %"setEnv without a grant must deny env.write, got: {r}")
r = Run("--permission --allow-env=" + VAR, "os.setEnv")
assert(r.find("OK") >= 0, %"setEnv with the name granted must proceed, got: {r}")
r = Run("--permission --allow-env=ALANG_GATE_FX_OTHER_VAR", "os.setEnv")
assert(r.find("DENIED env.write") >= 0, %"a foreign name grant must not admit setEnv, got: {r}")

# 2) unsetEnv follows the same per-name env.write contract.
r = Run("--permission", "os.unsetEnv")
assert(r.find("DENIED env.write") >= 0, %"unsetEnv without a grant must deny, got: {r}")
r = Run("--permission --allow-env=" + VAR, "os.unsetEnv")
assert(r.find("OK") >= 0, %"unsetEnv with the name granted must proceed, got: {r}")

# 3) Environment reads: env.read, per name.
r = Run("--permission", "os.getEnv")
assert(r.find("DENIED env.read") >= 0, %"getEnv without a grant must deny env.read, got: {r}")
r = Run("--permission --allow-env-read=" + VAR, "os.getEnv")
assert(r.find("OK") >= 0, %"getEnv with the name granted must proceed, got: {r}")

# 4) chDir and chmod are fs.write on the judged path.
r = Run("--permission", "os.chDir")
assert(r.find("DENIED fs.write") >= 0, %"chDir without a grant must deny fs.write, got: {r}")
r = Run("--permission --allow-fs=" + FX, "os.chDir")
assert(r.find("OK") >= 0, %"chDir with the dir granted must proceed, got: {r}")
r = Run("--permission", "os.chmod")
assert(r.find("DENIED fs.write") >= 0, %"os.chmod without a grant must deny fs.write, got: {r}")
r = Run("--permission --allow-fs=" + FX, "os.chmod")
assert(r.find("OK") >= 0, %"os.chmod with the dir granted must proceed, got: {r}")

# 5) The process family is the run.spawn toggle; --no-run wins.
for op : ["os.system", "os.popen", "os.popenBytes", "os.spawn", "os.kill"] {
  r = Run("--permission", op)
  assert(r.find("DENIED run.spawn") >= 0, %"{op} without a grant must deny run.spawn, got: {r}")
  r = Run("--permission --allow-run", op)
  assert(r.find("OK") >= 0, %"{op} with --allow-run must proceed, got: {r}")
  r = Run("--permission --allow-run --no-run", op)
  assert(r.find("DENIED run.spawn") >= 0, %"{op} must honor --no-run over --allow-run, got: {r}")
}

# 5b) A gated run may probe itself (signal 0) but never signal itself: the
#     structural refusal holds even under --allow-run.
r = Run("--permission --allow-run", "os.killSelf")
assert(r.find("DENIED run.spawn") >= 0, %"a self-targeted real signal must deny even under --allow-run, got: {r}")

fs.removeTree(FX)

<: "PASS: os gate matrix"
