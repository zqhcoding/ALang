#!al
# net capability flag matrix: legacy --allow-net (connect+listen), the
# direction split, bare whole-domain forms, deny precedence, and the
# ".suffix" host rule.
import os
import safety_test_util

bin = safety_test_util.SysExec()
dir = safety_test_util.EntryDir()

# 1. Legacy --allow-net HOST: connect and listen both granted for the host.
r = os.popen(%"{bin} --permission --allow-net 127.0.0.1 {dir}/flags_probe_net.al connect 2>&1")
assert(r.find("GATE-OK") >= 0 || r.find("OK") >= 0, %"allow-net must grant connects, got: {r}")
r = os.popen(%"{bin} --permission --allow-net 127.0.0.1 {dir}/flags_probe_net.al listen 2>&1")
assert(r.find("OK") >= 0, %"allow-net must grant listens, got: {r}")

# 2. --allow-net-connect: connect granted, listen refused.
r = os.popen(%"{bin} --permission --allow-net-connect 127.0.0.1 {dir}/flags_probe_net.al connect 2>&1")
assert(r.find("GATE-OK") >= 0 || r.find("OK") >= 0, %"allow-net-connect must grant connects, got: {r}")
r = os.popen(%"{bin} --permission --allow-net-connect 127.0.0.1 {dir}/flags_probe_net.al listen 2>&1")
assert(r.find("DENIED net.listen") >= 0, %"allow-net-connect must refuse listens, got: {r}")

# 3. --allow-net-listen: listen granted, connect refused.
r = os.popen(%"{bin} --permission --allow-net-listen 127.0.0.1 {dir}/flags_probe_net.al listen 2>&1")
assert(r.find("OK") >= 0, %"allow-net-listen must grant listens, got: {r}")
r = os.popen(%"{bin} --permission --allow-net-listen 127.0.0.1 {dir}/flags_probe_net.al connect 2>&1")
assert(r.find("DENIED net.connect") >= 0, %"allow-net-listen must refuse connects, got: {r}")

# 4. Bare direction flags grant the whole domain on their side only (empty
# = value form; a valued flag would swallow the script position).
r = os.popen(%"{bin} --permission --allow-net-connect= {dir}/flags_probe_net.al connect 2>&1")
assert(r.find("GATE-OK") >= 0 || r.find("OK") >= 0, %"bare allow-net-connect must grant all connects, got: {r}")
r = os.popen(%"{bin} --permission --allow-net-connect= {dir}/flags_probe_net.al listen 2>&1")
assert(r.find("DENIED net.listen") >= 0, %"bare allow-net-connect must refuse listens, got: {r}")
r = os.popen(%"{bin} --permission --allow-net-listen= {dir}/flags_probe_net.al listen 2>&1")
assert(r.find("OK") >= 0, %"bare allow-net-listen must grant all listens, got: {r}")
r = os.popen(%"{bin} --permission --allow-net= {dir}/flags_probe_net.al listen 2>&1")
assert(r.find("OK") >= 0, %"bare allow-net must grant everything, got: {r}")

# 5. --deny-net wins over every net grant, in both directions.
r = os.popen(%"{bin} --permission --allow-net 127.0.0.1 --deny-net 127.0.0.1 {dir}/flags_probe_net.al connect 2>&1")
assert(r.find("DENIED net.connect") >= 0, %"deny-net must win over allow-net connects, got: {r}")
r = os.popen(%"{bin} --permission --allow-net-listen 127.0.0.1 --deny-net 127.0.0.1 {dir}/flags_probe_net.al listen 2>&1")
assert(r.find("DENIED net.listen") >= 0, %"deny-net must win over allow-net-listen, got: {r}")

# 6. The ".suffix" rule: a suffix grant does not cover an IP literal.
r = os.popen(%"{bin} --permission --allow-net-connect .example.com {dir}/flags_probe_net.al connect 2>&1")
assert(r.find("DENIED net.connect") >= 0, %"suffix grants must not match IP literals, got: {r}")

# 7. Unconditional denials: --no-net-connect blocks every connect (even
# under a grant or -A); ungated runs are narrowed too.
r = os.popen(%"{bin} --permission --allow-net 127.0.0.1 --no-net-connect {dir}/flags_probe_net.al connect 2>&1")
assert(r.find("DENIED net.connect") >= 0, %"no-net-connect must beat a net connect grant, got: {r}")
r = os.popen(%"{bin} --permission --allow-net 127.0.0.1 --no-net-connect {dir}/flags_probe_net.al listen 2>&1")
assert(r.find("OK") >= 0, %"no-net-connect must keep granted listens working, got: {r}")
r = os.popen(%"{bin} -A --no-net-listen {dir}/flags_probe_net.al listen 2>&1")
assert(r.find("DENIED net.listen") >= 0, %"no-net-listen must beat the -A valve, got: {r}")
r = os.popen(%"{bin} --no-net-connect {dir}/flags_probe_net.al connect 2>&1")
assert(r.find("DENIED net.connect") >= 0, %"no-net-connect must narrow ungated runs, got: {r}")

print("PASS safety net flags")
