#!al
# Probe fixture: starts the echo program through an explicit shell with the
# process and the pty creation interface, and reports whether the capability
# gate admitted it. argv: proc | pty.
import os
import pty
import sys

mode = sys.argv[1]
try {
    if mode == "proc" {
        h = os.spawnProcess("echo", ["hi"], {"shell": true})
        h.wait()
    } else {
        p = pty.spawn(["echo", "hi"], 24, 80, {"shell": true})
        text = ""
        for i : range(50) {
            text = text + p.read(200)
            if text.find("hi") >= 0 {
                break
            }
        }
        p.close()
        if text.find("hi") < 0 {
            print("NO-OUTPUT")
        }
    }
    print("SPAWNED")
} catch e : CapabilityError {
    print("DENIED")
}
