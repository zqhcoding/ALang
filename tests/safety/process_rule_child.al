#!al
import os
import sys

mode = sys.argv[1]
if mode == "allow" {
    h = os.spawnProcess("/bin/echo", ["allowed"], {})
    assert(h.wait() == 0, "allowed spawn failed")
} else if mode == "deny" {
    try {
        os.spawnProcess("/bin/echo", ["denied"], {})
        assert(false, "denied executable was spawned")
    } catch e : CapabilityError {
        assert(e.capability == "run.spawn", "wrong capability: " + str(e.capability))
        print("DENY-OK")
    }
} else if mode == "kill" {
    try {
        os.kill(os.pid())
        assert(false, "kill of self must be rejected")
    } catch e : CapabilityError {
    }
}
