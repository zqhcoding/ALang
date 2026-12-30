#!al
# Governed-run fixture: starts a shell that exits immediately but leaves one
# background descendant in the shell's own process group, waits for the
# shell, and prints its exit code. On POSIX the descendant records its pid
# in the file the host passes; on Windows the descendant is a ping with a
# marker argument the host finds in the process list. argv: <pidfile path>
import os
import sys

pidfile = sys.argv[1]
p = void
if sys.platform == "windows" {
    p = os.spawnProcess("cmd.exe", ["/c", "start /b ping -n 31 127.0.0.1 >nul & echo DONE"])
} else {
    p = os.spawnProcess("/bin/sh", ["-c", "sleep 30 & echo $! > " + pidfile + "; echo DONE"])
}
print(p.wait())
