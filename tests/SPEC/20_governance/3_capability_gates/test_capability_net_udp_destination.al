#!al
# The udpSendTo gate judges the DESTINATION host (sendTo's third slot), not
# the bound handle in the first slot: a destination-specific grant admits the
# send, a destination deny rule wins even under a broad allow, and an
# ungranted destination is refused. Sending itself needs a listening-side
# grant for the local bind, so every case carries --allow-net-listen=0.0.0.0 (the
# bind host differs from the probe destination on purpose: a deny rule on the
# destination must not also block the fixture bind).
import os
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()

child = dir + "/udp_send_child.al"
LISTEN = "--allow-net-listen=0.0.0.0"

# 1) No connect-side grant: denied as net.connect on the destination.
r = os.popen(%"{bin} --permission {LISTEN} {child} 127.0.0.1 1 2>&1")
assert(r.find("DENIED net.connect 127.0.0.1") >= 0, %"ungated destination must deny, got: {r}")

# 2) The destination host granted: the send proceeds. A UDP send on loopback
#    is deterministic (no listener means the datagram is dropped after a
#    successful send), so SENT is the expected outcome.
r = os.popen(%"{bin} --permission {LISTEN} --allow-net=127.0.0.1 {child} 127.0.0.1 1 2>&1")
assert(r.find("SENT") >= 0, %"granted destination must send, got: {r}")

# 3) A destination deny rule wins even under a whole-net connect grant.
r = os.popen(%"{bin} --permission {LISTEN} --allow-net --deny-net=127.0.0.1 {child} 127.0.0.1 1 2>&1")
assert(r.find("DENIED net.connect 127.0.0.1") >= 0, %"deny rule must win for the granted-elsewhere destination, got: {r}")

# 4) A different destination grant does not admit this destination.
r = os.popen(%"{bin} --permission {LISTEN} --allow-net=docs.example.com {child} 127.0.0.1 1 2>&1")
assert(r.find("DENIED net.connect 127.0.0.1") >= 0, %"a foreign destination grant must not admit 127.0.0.1, got: {r}")

<: "PASS: capability udpSendTo destination gating"
