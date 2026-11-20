#!al
# fs capability flag matrix: legacy --allow-fs (both directions), the
# direction-split --allow-fs-read/--allow-fs-write, bare whole-domain
# forms, deny precedence, multi-path composition, runtime revoke narrowing,
# and audit mode recording.
import fs
import os
import path
import safety_test_util

bin = safety_test_util.SysExec()
dir = safety_test_util.EntryDir()
grantDir = dir + "/fs_flags_grant"
inFile = grantDir + "/probe.txt"
outside = dir + "/safety_test_util.al"

# Ungated driver sets up the fixture directory it will grant later.
if !fs.exists(grantDir) {
  fs.mkDir(grantDir)
}
fs.writeFile(inFile, "probe-content")

# 1. Legacy --allow-fs PATH: read and write under PATH, both denied outside.
r = os.popen(%"{bin} --permission --allow-fs {grantDir} {dir}/flags_probe_fs.al read {inFile} 2>&1")
assert(r.find("OK") >= 0, %"allow-fs must grant reads, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs {grantDir} {dir}/flags_probe_fs.al write {inFile} 2>&1")
assert(r.find("OK") >= 0, %"allow-fs must grant writes, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs {grantDir} {dir}/flags_probe_fs.al read {outside} 2>&1")
assert(r.find("DENIED fs.read") >= 0, %"allow-fs must not grant outside reads, got: {r}")

# 2. --allow-fs-read: reads granted, writes refused.
r = os.popen(%"{bin} --permission --allow-fs-read {grantDir} {dir}/flags_probe_fs.al read {inFile} 2>&1")
assert(r.find("OK") >= 0, %"allow-fs-read must grant reads, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs-read {grantDir} {dir}/flags_probe_fs.al write {inFile} 2>&1")
assert(r.find("DENIED fs.write") >= 0, %"allow-fs-read must refuse writes, got: {r}")

# 3. --allow-fs-write: writes granted, reads refused.
r = os.popen(%"{bin} --permission --allow-fs-write {grantDir} {dir}/flags_probe_fs.al write {inFile} 2>&1")
assert(r.find("OK") >= 0, %"allow-fs-write must grant writes, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs-write {grantDir} {dir}/flags_probe_fs.al read {inFile} 2>&1")
assert(r.find("DENIED fs.read") >= 0, %"allow-fs-write must refuse reads, got: {r}")

# 4. Bare direction flags grant the whole domain on their side only. The
# bare form is written with an empty = value: a valued flag would swallow
# the next argument (the script position) as its PATH.
r = os.popen(%"{bin} --permission --allow-fs-read= {dir}/flags_probe_fs.al read {outside} 2>&1")
assert(r.find("OK") >= 0, %"bare allow-fs-read must grant whole-fs reads, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs-read= {dir}/flags_probe_fs.al write {inFile} 2>&1")
assert(r.find("DENIED fs.write") >= 0, %"bare allow-fs-read must refuse writes, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs-write= {dir}/flags_probe_fs.al write {inFile} 2>&1")
assert(r.find("OK") >= 0, %"bare allow-fs-write must grant writes, got: {r}")
scratch = dir + "/fs_flags_scratch.txt"
r = os.popen(%"{bin} --permission --allow-fs= {dir}/flags_probe_fs.al write {scratch} 2>&1")
assert(r.find("OK") >= 0, %"bare allow-fs must grant whole-fs writes, got: {r}")
assert(fs.exists(scratch), "the whole-fs write must have landed")
fs.removeFile(scratch)

# 5. --deny-fs wins over every fs grant, in both directions.
r = os.popen(%"{bin} --permission --allow-fs {grantDir} --deny-fs {grantDir} {dir}/flags_probe_fs.al read {inFile} 2>&1")
assert(r.find("DENIED fs.read") >= 0, %"deny-fs must win over allow-fs reads, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs-read {grantDir} --deny-fs {grantDir} {dir}/flags_probe_fs.al read {inFile} 2>&1")
assert(r.find("DENIED fs.read") >= 0, %"deny-fs must win over allow-fs-read, got: {r}")

# 6. Multi-path composition: the denied path loses, the granted one works.
r = os.popen(%"{bin} --permission --allow-fs {grantDir} --allow-fs {dir} --deny-fs {grantDir} {dir}/flags_probe_fs.al write {inFile} 2>&1")
assert(r.find("DENIED fs.write") >= 0, %"deny-fs must shadow its path, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs {grantDir} --allow-fs {dir} --deny-fs {grantDir} {dir}/flags_probe_fs.al read {outside} 2>&1")
assert(r.find("OK") >= 0, %"the other granted path must keep working, got: {r}")

# 7. Runtime revoke narrows a CLI grant mid-run.
r = os.popen(%"{bin} --permission --allow-fs {grantDir} {dir}/flags_probe_fs_revoke.al write {inFile} 2>&1")
assert(r.find("DENIED fs.write") >= 0, %"runtime revoke must close a granted write door, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs {grantDir} {dir}/flags_probe_fs_revoke.al read {inFile} 2>&1")
assert(r.find("OK") >= 0, %"runtime revoke must keep the granted read door, got: {r}")

# 9. Unconditional denials: --no-fs-write blocks every write (even under
# a grant or -A) while granted reads keep working; ungated runs are narrowed
# too.
r = os.popen(%"{bin} --permission --allow-fs {grantDir} --no-fs-write {dir}/flags_probe_fs.al write {inFile} 2>&1")
assert(r.find("DENIED fs.write") >= 0, %"no-fs-write must beat an fs write grant, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs {grantDir} --no-fs-write {dir}/flags_probe_fs.al read {inFile} 2>&1")
assert(r.find("OK") >= 0, %"no-fs-write must keep granted reads working, got: {r}")
r = os.popen(%"{bin} -A --no-fs-write {dir}/flags_probe_fs.al write {inFile} 2>&1")
assert(r.find("DENIED fs.write") >= 0, %"no-fs-write must beat the -A valve, got: {r}")
r = os.popen(%"{bin} --no-fs-write {dir}/flags_probe_fs.al write {inFile} 2>&1")
assert(r.find("DENIED fs.write") >= 0, %"no-fs-write must narrow ungated runs, got: {r}")
r = os.popen(%"{bin} --no-fs-read {dir}/flags_probe_fs.al read {inFile} 2>&1")
assert(r.find("DENIED fs.read") >= 0, %"no-fs-read must narrow ungated runs, got: {r}")

# 10. Audit mode records the violation instead of denying (the write runs).
r = os.popen(%"{bin} --permission --permission-audit --allow-fs-read {grantDir} {dir}/flags_probe_fs.al write {inFile} 2>&1")
assert(r.find("[CAPABILITY-AUDIT]") >= 0 && r.find("\"fs.write\"") >= 0, %"audit must record the write, got: {r}")
assert(r.find("OK") >= 0, %"audit mode must not deny, got: {r}")

fs.removeTree(grantDir)
print("PASS safety fs flags")
