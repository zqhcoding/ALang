#!al
# Delayed-response HTTP fixture for SPEC validation tests (12.3.3).
# Serves 127.0.0.1:<port>; any path /delay/<seconds> responds after that many
# seconds with body "ok-sleep-<seconds>", where <seconds> keeps the Python
# str(float) shape of the original fixture (integral values render as "N.0" -
# ALang str(3.0) prints "3", so the ".0" is re-added here). Paths without a
# delay respond immediately; an unparsable seconds segment counts as 0.
# Usage: al delay_server.al [port] [lifetimeSec]
#   port        defaults to 19199
#   lifetimeSec optional self-stop deadline so manual runs terminate on their
#               own; the suite runner omits it and stops the process itself.
import http
import os
import sys
import time

function DelaySeconds(p) {
    i = p.find("/delay/")
    if i == -1 {
        return 0.0
    }
    rest = p.slice(i + 7)
    j = rest.find("/")
    seg = ""
    if j == -1 {
        seg = rest
    } else {
        seg = rest.slice(0, j)
    }
    f
    f = 0.0
    try {
        f = float(seg)
    } catch e {
        f = 0.0
    }
    return f
}

function PyFloatStr(f) {
    s = str(f)
    if s.find(".") == -1 {
        return s + ".0"
    }
    return s
}

function Handler(req) {
    delay = DelaySeconds(req["path"])
    if delay > 0.0 {
        time.sleep(delay)
    }
    return "ok-sleep-" + PyFloatStr(delay)
}

port
port = 19199
if sys.argv.len >= 2 {
    port = int(sys.argv[1])
}

lifetime
lifetime = 0
if sys.argv.len >= 3 {
    try {
        lifetime = int(sys.argv[2])
    } catch e {
        lifetime = 0
    }
}

s = http.server("127.0.0.1", port, Handler)
if lifetime > 0 {
    function Stopper() {
        time.sleep(lifetime)
        s.stop()
    }
    co Stopper()
}
print("listening on " + str(port))
s.serve()
<: "DELAY-SERVER-EXIT"
