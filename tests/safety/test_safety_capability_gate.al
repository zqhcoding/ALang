#!al
# Capability-gate contract: with the permission gate on, side-effecting
# operations are denied with a catchable CapabilityError naming the
# capability and resource; the matching --allow flag grants them; the
# ungated default run is unaffected; audit mode records without denying.
import fs
import os
import safety_test_util

bin = safety_test_util.SysExec()
dir = safety_test_util.EntryDir()

function RunChild(flags) {
  return os.popen(%"{bin} {flags} {dir}/safety_child_fs_write.al 2>&1")
}

# 1. Ungated default: the write succeeds (seat-belt semantics unchanged).
r = RunChild("")
assert(r.find("WROTE") >= 0, %"ungated run must succeed, got: {r}")

# 2. Gated: fs.write is denied with a typed CapabilityError.
r = RunChild("--permission")
assert(r.find("CapabilityError") >= 0, %"gated run must deny, got: {r}")
assert(r.find("fs.write") >= 0, %"denial must name the capability, got: {r}")

# 3. The matching --allow flag grants the operation.
r = RunChild("--permission --allow-fs=.")
assert(r.find("WROTE") >= 0, %"allow-fs must grant, got: {r}")

# 4. --deny-fs wins over --allow-fs.
r = RunChild("--permission --allow-fs=/ --deny-fs=.")
assert(r.find("CapabilityError") >= 0, %"deny-fs must win, got: {r}")

# 5. eval: denied by the gate, granted with --allow-eval.
r = os.popen(%"{bin} --permission {dir}/safety_child_eval.al 2>&1")
assert(r.find("CapabilityError") >= 0 && r.find("'eval'") >= 0, %"permission eval must deny, got: {r}")
r = os.popen(%"{bin} --permission --allow-eval {dir}/safety_child_eval.al 2>&1")
assert(r.find("2") >= 0, %"allow-eval must grant, got: {r}")

# 6. spawn: os.system is denied by the gate.
r = os.popen(%"{bin} --permission {dir}/safety_child_spawn.al 2>&1")
assert(r.find("CapabilityError") >= 0 && r.find("run.spawn") >= 0, %"permission spawn must deny, got: {r}")

# 7. env: os.getEnv is denied unless the variable is allowed by name.
r = os.popen(%"{bin} --permission {dir}/safety_child_env.al 2>&1")
assert(r.find("env.read") >= 0, %"env.read must deny, got: {r}")
r = os.popen(%"{bin} --permission --allow-env=ALANG_SAFETY_PROBE {dir}/safety_child_env.al 2>&1")
assert(r.find("VALUE=") >= 0 && r.find("CapabilityError") < 0, %"allow-env must grant, got: {r}")

# 8. Audit mode records the violation line but does NOT deny the operation.
r = os.popen(%"{bin} --permission --permission-audit {dir}/safety_child_fs_write.al 2>&1")
assert(r.find("WROTE") >= 0, %"audit mode must not deny, got: {r}")

fs.removeFile("safety_out_tmp.txt")
print("PASS safety capability gate")
