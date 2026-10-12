# issue_177_repro_mouse_spin.al -- reproduction driver for
# issue_177_eventloop_input_wake_spin_20261010.md (VM event loop loses its
# idle park after a mouse input event and spins at ~100% CPU for the rest
# of the process lifetime).
#
# Usage (paths neutralized via env vars; run from the FreeAccess checkout
# with sibling ALang/ATUI checkouts deployed):
#   AL_BIN=<alang>/output/bin/al \
#   AL_MODULE_PATH=<atui>/native/lib FA_START_DIR=$PWD \
#     /usr/bin/time -l $AL_BIN reviews/issues/issue_177_repro_mouse_spin.al
#
# What it does: spawns the FreeAccess app in a pty, idles 3s, sends ONE SGR
# mouse click (press + release), idles 8s more, writes the quit key, and
# reports whether the app exited within 5s.
#
# Expected (healthy VM): the app idles at a few percent CPU (measured user
# time < 0.5s total) and exits within 5s after 'q' (driver prints
# "still-alive: false").
# Observed (bug): the first mouse click flips the app to a sustained
# ~80-100% CPU spin (measured user time > 10s) and the quit key no longer
# takes effect within 5s ("still-alive: true").
#
# Trigger isolation: removing the two mouse-write lines keeps the CPU at
# baseline (keyboard events and pure idling do not reproduce).

import os
import pty
import time
alBin = os.getEnv("AL_BIN", "output/bin/al")
appEntry = os.getEnv("AL_APP", "main.al")
p = pty.spawn([alBin, appEntry], 24, 80)
time.sleep(3)
p.write("\x1b[<0;5;3M")
time.sleep(0.05)
p.write("\x1b[<0;5;3m")
time.sleep(30)
p.write("q")
time.sleep(5)
println("still-alive: " + str(p.poll()))
p.close()
