#!al
# Fault-window probe. argv: <mode> <target> <out>
# win: six throttled write attempts spaced by a virtual 100 ms sleep, each
#      attempt logged with its outcome and the virtual monotonic time.
# eac: one write against an EACCES rule; reports the caught error.
# conn: one tcpConnect against an ECONNREFUSED rule; reports the caught error.
import fs
import socket
import sys
import time

mode = sys.argv[1]
target = sys.argv[2]
out = sys.argv[3]
lines = ""
if mode == "win" {
    for i : range(6) {
        ok = true
        try {
            fs.writeFile(target, "x")
        } catch e : PermissionError {
            ok = false
        }
        lines = lines + (ok ? "S@" + str(time.monotonicMs()) : "F@" + str(time.monotonicMs())) + "\n"
        fs.writeFile(out, lines)
        time.sleep(0.1)
    }
}
if mode == "eac" {
    threw = false
    errnoVal = ""
    try {
        fs.writeFile(target, "x")
    } catch e : PermissionError {
        threw = true
        errnoVal = str(e.errno)
    }
    fs.writeFile(out, threw ? "EAC " + errnoVal + "\n" : "EAC-MISSING\n")
}
if mode == "conn" {
    threw = false
    errnoVal = ""
    try {
        socket.tcpConnect("127.0.0.1", 1, 0.5)
    } catch e : OSError {
        threw = true
        errnoVal = str(e.errno)
    }
    fs.writeFile(out, threw ? "CONN " + errnoVal + "\n" : "CONN-MISSING\n")
}
