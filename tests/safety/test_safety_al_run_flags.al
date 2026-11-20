#!al
# al run forwarding matrix: the run subcommand carries every capability
# flag to the child interpreter (prefix and valued forms), so governance
# flags compose identically under `al run`.
import os
import safety_test_util

bin = safety_test_util.SysExec()
dir = safety_test_util.EntryDir()

# 1. Valued flag forwarding: --allow-fs-read carries its value to the child.
r = os.popen(%"{bin} run --json --allow-fs-read {dir} {dir}/flags_probe_fs.al read {dir}/safety_test_util.al 2>&1")
assert(r.find("OK") >= 0, %"run must forward --allow-fs-read with its value, got: {r}")
r = os.popen(%"{bin} run --json --allow-fs-read {dir} {dir}/flags_probe_fs.al write {dir}/safety_test_util.al 2>&1")
assert(r.find("DENIED fs.write") >= 0, %"run must forward the grant's direction limit, got: {r}")

# 2. Composed read-only recipe forwarding: the grant + unconditional-deny pair
# reaches the child.
r = os.popen(%"{bin} run --json --allow-fs-read= --no-fs-write {dir}/flags_probe_ro.al write {dir}/safety_test_util.al 2>&1")
assert(r.find("DENIED fs.write") >= 0, %"run must forward the hard write denial, got: {r}")
r = os.popen(%"{bin} run --json --allow-fs-read= {dir}/flags_probe_ro.al read {dir}/safety_test_util.al 2>&1")
assert(r.find("OK") >= 0, %"run must forward the whole-fs read grant, got: {r}")

# 3. Denial forwarding: --no-run overrides what the child would otherwise allow.
r = os.popen(%"{bin} run --json --no-run {dir}/flags_probe_toggle.al spawn 2>&1")
assert(r.find("DENIED run.spawn") >= 0, %"run must forward --no-run, got: {r}")
r = os.popen(%"{bin} run --json --deny-native json {dir}/flags_probe_native.al 2>&1")
assert(r.find("DENIED") >= 0, %"run must forward --deny-native, got: {r}")

# 4. The =value form forwards too (prefix match accepts --flag=value).
r = os.popen(%"{bin} run --json --allow-fs-read={dir} {dir}/flags_probe_fs.al read {dir}/safety_test_util.al 2>&1")
assert(r.find("OK") >= 0, %"run must forward the =value form, got: {r}")

print("PASS safety al run flags")
