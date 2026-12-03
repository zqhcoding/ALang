#!al
# Guard: the net/fs gate decisions must survive spelling tricks. Three
# bypass forms from the gate-bypass family:
#   1. userinfo smuggling: "name:pass@real-host" must be judged by the host
#      the transport actually dials (the last '@' wins over the colon cut),
#      with and without a trailing port.
#   2. case-variant deny rules: on a case-insensitive volume (macOS/Windows)
#      a deny rule spelled in one case must still match a path spelled in
#      another. Skipped with a diagnostic on case-sensitive volumes.
#   3. listen on an unresolvable host: the gate judged the name, so a DNS
#      failure must fail the call (DnsError), never silently widen the bind
#      to every interface.
import fs
import os
import path
import safety_test_util
import sys

bin = safety_test_util.SysExec()
dir = safety_test_util.EntryDir()

# ---- 1. userinfo host smuggling (net.connect judged by the dialed host) ----
r = os.popen(%"{bin} --permission --allow-net-connect evil.example {dir}/safety_child_net_host.al connect 'evil.example:x@127.0.0.1' 80 2>&1")
assert(r.find("DENIED net.connect") >= 0, %"userinfo smuggle without port must be denied by the dialed host, got: {r}")

r = os.popen(%"{bin} --permission --allow-net-connect evil.example {dir}/safety_child_net_host.al connect 'evil.example:x@127.0.0.1:80' 80 2>&1")
assert(r.find("DENIED net.connect") >= 0, %"userinfo smuggle with port must be denied by the dialed host, got: {r}")

# Positive control: a plain userinfo prefix on an allowed host stays allowed
# (the gate strips the userinfo, then judges 127.0.0.1).
r = os.popen(%"{bin} --permission --allow-net-connect 127.0.0.1 {dir}/safety_child_net_host.al connect 'someuser@127.0.0.1' 80 2>&1")
assert(r.find("DENIED") < 0, %"allowed host with a userinfo prefix must not be denied, got: {r}")

# ---- 2. case-variant deny rules (only meaningful on insensitive volumes) ----
scratch = path.join(dir, ".tmp_gate_bypass_" + str(os.pid()))
if fs.exists(scratch) {
    fs.removeTree(scratch)
}
fs.mkDir(scratch)
try {
    probe = path.join(scratch, "CaseProbe_Zz")
    fs.mkDir(probe)
    if fs.exists(path.join(scratch, "caseprobe_zz")) {
        denyDir = path.join(scratch, "denydir")
        # On this volume both spellings are the same directory.
        fs.mkDir(denyDir)
        fs.writeFile(path.join(denyDir, "keep.txt"), "x")
        grant = scratch
        # deny rule lowercase, operation path uppercase: must still be denied
        r = os.popen(%"{bin} --permission --allow-fs {grant} --deny-fs {denyDir} {dir}/flags_probe_fs.al write {scratch}/DENYDIR/x.txt 2>&1")
        assert(r.find("DENIED fs.write") >= 0, %"case-variant deny rule must still match, got: {r}")
        # exact-case control: the same rule spelled as the operation path
        r = os.popen(%"{bin} --permission --allow-fs {grant} --deny-fs {scratch}/DENYDIR {dir}/flags_probe_fs.al write {scratch}/DENYDIR/x.txt 2>&1")
        assert(r.find("DENIED fs.write") >= 0, %"exact-case deny rule must match, got: {r}")
        # positive control: writing outside the denied dir stays allowed
        r = os.popen(%"{bin} --permission --allow-fs {grant} --deny-fs {denyDir} {dir}/flags_probe_fs.al write {scratch}/outside.txt 2>&1")
        assert(r.find("OK") >= 0, %"write outside the denied dir must stay allowed, got: {r}")
    } else {
        <: "NOTE: case-sensitive volume; the case-variant deny section is inert here"
    }
} finally {
    fs.removeTree(scratch)
}

# ---- 3. listen on an unresolvable host fails instead of widening ----
port = 48310 + int(os.pid() % 500)
r = os.popen(%"{bin} --permission --allow-net-listen nonexistent.invalid {dir}/safety_child_net_host.al listen nonexistent.invalid {port} 2>&1")
assert(r.find("DNS-ERR") >= 0, %"an unresolvable listen host must fail with DnsError, got: {r}")

# Positive control: a resolvable host under a matching grant still listens.
r = os.popen(%"{bin} --permission --allow-net-listen 127.0.0.1 {dir}/safety_child_net_host.al listen 127.0.0.1 {port} 2>&1")
assert(r.find("OK") >= 0, %"a resolvable listen host under a matching grant must succeed, got: {r}")

print("PASS safety gate bypass family")
