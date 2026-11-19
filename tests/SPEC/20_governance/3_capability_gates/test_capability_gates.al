#!al
# SPEC 20.3: fs.read/fs.write gate semantics -- deny by default, the
# matching --allow-fs grants, --deny-fs wins over --allow-fs.
import fs
import os
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()

r = os.popen(%"{bin} --permission {dir}/gate_child_fs.al 2>&1")
assert(r.find("CapabilityError") >= 0 && r.find("fs.write") >= 0, %"gated fs.write must deny, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs=. {dir}/gate_child_fs.al 2>&1")
assert(r.find("WROTE") >= 0, %"allow-fs must grant, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs=/ --deny-fs=. {dir}/gate_child_fs.al 2>&1")
assert(r.find("CapabilityError") >= 0, %"deny-fs must win, got: {r}")
fs.removeFile("gate_out_tmp.txt")
<: "PASS: §20.3 capability gates"
