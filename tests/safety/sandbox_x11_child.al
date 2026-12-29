#!al
# Child fixture: reports whether this process can complete an X11 protocol
# handshake with the display server named by DISPLAY.
import os
import sys

display = os.getEnv("DISPLAY")
if display == void || display == "" {
    print("X11-NO-DISPLAY")
    sys.exit(1)
}
probe = os.popen("xdpyinfo -display \"" + display + "\" 2>&1 && echo X11-HANDSHAKE-OK")
if probe.find("X11-HANDSHAKE-OK") >= 0 {
    print("X11-OK")
} else {
    print("X11-DENIED")
}
