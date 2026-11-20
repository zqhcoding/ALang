#!al
# Representative recipes from SPEC 20.11, pinned end to end: the agent
# recipe, the read-only forms (composable / strict / with an exception),
# a networked client with a secret variable, a build-style grant, the
# audit-first workflow, and CI resource budgets.
import fs
import os
import path
import sys

bin = sys.executable
dir = path.dirName(sys.argv[0])
inFile = dir + "/recipe_probe.txt"
fs.writeFile(inFile, "probe-content")

# --- agent recipe: gate + hard budget (unconditional flag name, not prose) ---------------------------------------
r = os.popen(%"{bin} --permission --timeout-ms=600000 --timeout-hard {dir}/recipe_probe.al spawn 2>&1")
assert(r.find("DENIED run.spawn") >= 0, %"the agent recipe must deny spawn, got: {r}")
r = os.popen(%"{bin} --permission --timeout-ms=600000 --timeout-hard {dir}/recipe_probe.al eval 2>&1")
assert(r.find("DENIED eval") >= 0, %"the agent recipe must deny eval, got: {r}")

# --- read-only, composable form --------------------------------------------
r = os.popen(%"{bin} --permission --allow-fs-read= --allow-env-read= {dir}/recipe_probe.al read {inFile} 2>&1")
assert(r.find("OK") >= 0, %"read-only must grant reads, got: {r}")
r = os.popen(%"{bin} --permission --allow-fs-read= --allow-env-read= {dir}/recipe_probe.al write {inFile} 2>&1")
assert(r.find("DENIED fs.write") >= 0, %"read-only must deny writes, got: {r}")

# --- read-only with a single writable output directory ----------------------
r = os.popen(%"{bin} --permission --allow-fs-read= --allow-env-read= --allow-fs-write {dir} {dir}/recipe_probe.al write {inFile} 2>&1")
assert(r.find("OK") >= 0, %"the output-dir grant must compose with read-only, got: {r}")

# --- read-only, strict form (unconditional denials survive -A) ----------------------
r = os.popen(%"{bin} -A --allow-fs-read= --allow-env-read= --no-fs-write --no-env-write {dir}/recipe_probe.al write {inFile} 2>&1")
assert(r.find("DENIED fs.write") >= 0, %"the strict form must deny writes even under -A, got: {r}")

# --- networked client: one host + one secret variable ------------------------
r = os.popen(%"{bin} --permission --allow-net-connect=api.example.com --allow-env-read=API_TOKEN {dir}/recipe_probe.al connect 2>&1")
assert(r.find("DENIED net.connect") >= 0, %"a single-host grant must deny other hosts, got: {r}")
r = os.popen(%"{bin} --permission --allow-net-connect=api.example.com --allow-env-read=API_TOKEN {dir}/recipe_probe.al setenv API_TOKEN 2>&1")
assert(r.find("DENIED env.write") >= 0, %"an env-read grant must deny writes, got: {r}")

# --- build-style grant: a writable workdir plus subprocesses ------------------
r = os.popen(%"{bin} --permission --allow-fs {dir} --allow-run {dir}/recipe_probe.al spawn 2>&1")
assert(r.find("OK") >= 0, %"the build recipe must allow subprocesses, got: {r}")

# --- audit-first workflow: violations recorded, not denied --------------------
r = os.popen(%"{bin} --permission --permission-audit {dir}/recipe_probe.al write {inFile} 2>&1")
assert(r.find("[CAPABILITY-AUDIT]") >= 0 && r.find("\"fs.write\"") >= 0, %"audit must record the violation, got: {r}")

# --- CI budgets (ungated): quota ceilings without the gate; note that
# --timeout-ms implicitly turns the gate on, so this pin uses quotas only.
r = os.popen(%"{bin} --max-coroutines=2 --max-output-bytes=100000 {dir}/recipe_probe.al read {inFile} 2>&1")
assert(r.find("OK") >= 0, %"ungated quotas must not block normal reads, got: {r}")

fs.removeFile(inFile)
<: "PASS: recipes"
