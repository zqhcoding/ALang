#!al
# `al run --json` contract: the envelope carries ok/exitCode/diagnostics/
# stdout/stderr/durationMs/events; compile errors surface with codes before
# execution; a gated child's audit lines parse into structured events.
import os
import cli_run_util

bin = cli_run_util.SysExec()
dir = cli_run_util.EntryDir()

okScript = dir + "/cli_run_json_ok.al"
badScript = dir + "/cli_run_json_bad.al"
auditScript = dir + "/cli_run_json_audit.al"

# 1. Successful run: streams captured, ok true, exit 0.
r = os.popen(%"{bin} run --json {okScript}")
assert(r.find("\"ok\":true") >= 0, %"ok run must report ok, got: {r}")
assert(r.find("HELLO-STDOUT") >= 0, %"stdout must be captured, got: {r}")

# 2. Compile error: diagnostics carry the stage code, nothing executes.
r = os.popen(%"{bin} run --json {badScript}")
assert(r.find("\"ok\":false") >= 0, %"bad run must report not-ok, got: {r}")
assert(r.find("AL2001") >= 0, %"diagnostics must carry the compile code, got: {r}")
assert(r.find("NO-EXEC") < 0, %"a failing script must not execute, got: {r}")

# 3. Audit events: a gated child's violations become structured events.
r = os.popen(%"{bin} run --json --permission-audit {auditScript}")
assert(r.find("\"capability\":\"fs.write\"") >= 0, %"audit events must parse, got: {r}")
assert(r.find("\"ok\":true") >= 0, %"audit mode must not deny, got: {r}")

print("PASS cli run json")
