#!al
# Dead-object REF hits surface as catchable RuntimeErrors (the 7251a292
# default), not process kills. This guard runs the engineered alias-race
# shapes under the default throw action and CATCHES the dead-ref
# RuntimeError: the process must survive the hit and keep running.
#
# Regression faces covered (any of them converts the race hit from
# "caught + continue" into process death -> FAIL_CRASH/FAIL):
#   - throw mode reverted to abort (the churn run dies with rc 139);
#   - the thrown error became uncatchable (the loop dies with the error);
#   - the unref side started throwing from destructor context (crash).
#
# The alias window is timing-dependent (that is the nature of the
# application-level race the feature diagnoses): when the window does not
# hit, the run completes without catching anything and still passes - the
# no-bust contract. The window shape below is the park-churn alias family
# (fresh per-round list + parked for-in body + receiver re-dock + churner)
# that historically hit under GC pressure.
# Self-contained: stdlib only.

import time
import os

if os.getEnv("AL_DEAD_REF_ACTION", "") == "abort" {
    # The abort contract is the pre-7251a292 behavior and kills the
    # process by design; the throw contract is exercised elsewhere.
    print("SKIP: AL_DEAD_REF_ACTION=abort pins the kill contract")
    exit(0)
}

evCh = channel(1)
tick = channel(1)
caught = 0
sink = []

class ParamParser {
    function Parse(bs) {
        params = []
        cur = 0
        seen = false
        sgr = false
        i = 0
        n = len(bs)
        while i < n {
            b = bs[i]
            if b == 59 {
                params.append(cur)
                cur = 0
                seen = false
            } elif b == 60 && !seen {
                sgr = true
                seen = true
            } elif b >= 48 && b <= 57 {
                cur = cur * 10 + (b - 48)
                seen = true
            }
            i = i + 1
        }
        if seen {
            params.append(cur)
        }
        if sgr {
            params.insert(0, -1)
        }
        return params
    }
}

parser = ParamParser()

// Concurrent churner: recycle freed node addresses so a stale alias lands
// on freed/reused slab memory (big strings + growing containers).
function Churner(rounds) {
    i = 0
    while i < rounds {
        s = ""
        j = 0
        while j < 64 {
            s = s + "abcdefgh"
            j = j + 1
        }
        sink.append(s)
        if sink.len > 200 {
            sink.clear()
        }
        i = i + 1
        time.sleep(0.001)
    }
    evCh.send(1)
}
churner = co Churner(4000)

round = 0
while round < 600 {
    // Fresh list per round via the parser shape; the parked for-in body
    // opens the cross-thread alias window (GC + churner run while parked).
    bs = []
    k = 0
    while k < 24 {
        bs.append(k % 60)
        k = k + 1
    }
    lst = parser.Parse(bs)
    try {
        for item : lst {
            sink.append(item)
            // Real park inside the body: other workers + GC run here while
            // the iteration state still aliases the (round-local) list.
            channelSelect([[tick, "recv"]], 1)
            if sink.len > 400 {
                sink.clear()
            }
        }
    } catch e {
        if str(e).contains("freed") || str(e).contains("dead") {
            caught = caught + 1
        } else {
            raise
        }
    }
    if evCh.tryRecv() != void {
        break
    }
    round = round + 1
}

// The process survived the race window(s). Survivors must read intact.
assert(parser.Parse([48, 59, 49]).len == 2, "parser intact after the race window")
assert(caught >= 0, "catch counter readable")
print("dead-ref throw-mode guard: caught=" + str(caught))
<: "PASS"
