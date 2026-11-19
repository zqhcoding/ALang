#!al
# SPEC 20.6: native-module loading gate -- --no-native forbids every
# dlopen (stdlib natives included); --allow-native=<mod> whitelists; the
# ungated default imports normally.
import fs
import os
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()

r = os.popen(%"{bin} --permission --no-native {dir}/native_child_fs.al 2>&1")
assert(r.find("CapabilityError") >= 0 && r.find("native.load") >= 0, %"no-native must deny the import, got: {r}")
r = os.popen(%"{bin} --permission --allow-native=fs {dir}/native_child_fs.al 2>&1")
assert(r.find("native.load") < 0, %"allow-native must whitelist the import, got: {r}")
assert(r.find("fs.write") >= 0, %"whitelisted import still passes the function-level gate, got: {r}")
r = os.popen(%"{bin} {dir}/native_child_fs.al 2>&1")
assert(r.find("WROTE") >= 0, %"ungated import must succeed, got: {r}")
fs.removeFile("native_out_tmp.txt")
<: "PASS: §20.6 native load gate"
