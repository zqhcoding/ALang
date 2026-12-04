#!al
# The pty.spawn path is part of the run.spawn capability: a gated run
# without the grant is denied, --allow-run admits it, and an ungated run is
# unaffected. POSIX only (uses /bin/echo as the child program).
import os
import path
import sys

if sys.platform == "windows" {
    <: "SKIP: POSIX-only test (the spawn gate uses /bin/echo as the child)"
    exit(0)
}

bin = sys.executable
dir = path.dirName(sys.argv[0])
child = dir + "/spawn_gate_child.al"

# 1) Gated without a grant: denied naming run.spawn.
r = os.popen(%"{bin} --permission {child} 2>&1")
assert(r.find("CapabilityError") >= 0 && r.find("run.spawn") >= 0,
       %"gated pty.spawn must deny as run.spawn, got: {r}")
assert(r.find("SPAWNED") < 0, %"the denied spawn must not start a child, got: {r}")

# 2) Gated with --allow-run: the spawn proceeds.
r = os.popen(%"{bin} --permission --allow-run {child} 2>&1")
assert(r.find("SPAWNED") >= 0, %"allow-run must admit pty.spawn, got: {r}")

# 3) --no-run refuses even alongside the grant (unconditional deny wins).
r = os.popen(%"{bin} --no-run --allow-run {child} 2>&1")
assert(r.find("CapabilityError") >= 0, %"--no-run must win over --allow-run, got: {r}")

<: "PASS: pty spawn gate"
