#!al
# env capability flag matrix: legacy --allow-env (both directions), the
# direction split, bare whole-domain forms, and deny precedence.
import os
import safety_test_util

bin = safety_test_util.SysExec()
dir = safety_test_util.EntryDir()

# 1. Legacy --allow-env: read and write both granted for the named variable.
r = os.popen(%"{bin} --permission --allow-env ALANG_FLAGS_PROBE {dir}/flags_probe_env.al getenv ALANG_FLAGS_PROBE 2>&1")
assert(r.find("OK") >= 0, %"allow-env must grant reads, got: {r}")
r = os.popen(%"{bin} --permission --allow-env ALANG_FLAGS_PROBE {dir}/flags_probe_env.al setenv ALANG_FLAGS_PROBE 2>&1")
assert(r.find("OK") >= 0, %"allow-env must grant writes, got: {r}")
r = os.popen(%"{bin} --permission --allow-env ALANG_FLAGS_PROBE {dir}/flags_probe_env.al getenv ALANG_OTHER_PROBE 2>&1")
assert(r.find("DENIED env.read") >= 0, %"allow-env must not grant other variables, got: {r}")

# 2. --allow-env-read: reads granted, writes refused.
r = os.popen(%"{bin} --permission --allow-env-read ALANG_FLAGS_PROBE {dir}/flags_probe_env.al getenv ALANG_FLAGS_PROBE 2>&1")
assert(r.find("OK") >= 0, %"allow-env-read must grant reads, got: {r}")
r = os.popen(%"{bin} --permission --allow-env-read ALANG_FLAGS_PROBE {dir}/flags_probe_env.al setenv ALANG_FLAGS_PROBE 2>&1")
assert(r.find("DENIED env.write") >= 0, %"allow-env-read must refuse writes, got: {r}")

# 3. --allow-env-write: writes granted, reads refused.
r = os.popen(%"{bin} --permission --allow-env-write ALANG_FLAGS_PROBE {dir}/flags_probe_env.al setenv ALANG_FLAGS_PROBE 2>&1")
assert(r.find("OK") >= 0, %"allow-env-write must grant writes, got: {r}")
r = os.popen(%"{bin} --permission --allow-env-write ALANG_FLAGS_PROBE {dir}/flags_probe_env.al getenv ALANG_FLAGS_PROBE 2>&1")
assert(r.find("DENIED env.read") >= 0, %"allow-env-write must refuse reads, got: {r}")

# 4. Bare direction flags grant the whole domain on their side only (empty
# = value form; a valued flag would swallow the script position).
r = os.popen(%"{bin} --permission --allow-env-read= {dir}/flags_probe_env.al getenv ALANG_ANY_PROBE 2>&1")
assert(r.find("OK") >= 0, %"bare allow-env-read must grant all reads, got: {r}")
r = os.popen(%"{bin} --permission --allow-env-read= {dir}/flags_probe_env.al setenv ALANG_ANY_PROBE 2>&1")
assert(r.find("DENIED env.write") >= 0, %"bare allow-env-read must refuse writes, got: {r}")
r = os.popen(%"{bin} --permission --allow-env-write= {dir}/flags_probe_env.al setenv ALANG_ANY_PROBE 2>&1")
assert(r.find("OK") >= 0, %"bare allow-env-write must grant all writes, got: {r}")
r = os.popen(%"{bin} --permission --allow-env= {dir}/flags_probe_env.al setenv ALANG_ANY_PROBE 2>&1")
assert(r.find("OK") >= 0, %"bare allow-env must grant everything, got: {r}")

# 5. --deny-env wins over every env grant.
r = os.popen(%"{bin} --permission --allow-env ALANG_FLAGS_PROBE --deny-env ALANG_FLAGS_PROBE {dir}/flags_probe_env.al getenv ALANG_FLAGS_PROBE 2>&1")
assert(r.find("DENIED env.read") >= 0, %"deny-env must win over allow-env reads, got: {r}")
r = os.popen(%"{bin} --permission --allow-env-write ALANG_FLAGS_PROBE --deny-env ALANG_FLAGS_PROBE {dir}/flags_probe_env.al setenv ALANG_FLAGS_PROBE 2>&1")
assert(r.find("DENIED env.write") >= 0, %"deny-env must win over allow-env-write, got: {r}")

# 6. Unconditional denials: --no-env-write blocks every write (even under
# a grant or -A); ungated runs are narrowed too.
r = os.popen(%"{bin} --permission --allow-env ALANG_FLAGS_PROBE --no-env-write {dir}/flags_probe_env.al setenv ALANG_FLAGS_PROBE 2>&1")
assert(r.find("DENIED env.write") >= 0, %"no-env-write must beat an env write grant, got: {r}")
r = os.popen(%"{bin} --permission --allow-env ALANG_FLAGS_PROBE --no-env-write {dir}/flags_probe_env.al getenv ALANG_FLAGS_PROBE 2>&1")
assert(r.find("OK") >= 0, %"no-env-write must keep granted reads working, got: {r}")
r = os.popen(%"{bin} -A --no-env-write {dir}/flags_probe_env.al setenv ALANG_FLAGS_PROBE 2>&1")
assert(r.find("DENIED env.write") >= 0, %"no-env-write must beat the -A valve, got: {r}")
r = os.popen(%"{bin} --no-env-read {dir}/flags_probe_env.al getenv ALANG_FLAGS_PROBE 2>&1")
assert(r.find("DENIED env.read") >= 0, %"no-env-read must narrow ungated runs, got: {r}")

print("PASS safety env flags")
