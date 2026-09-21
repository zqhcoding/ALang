# Test: main-coroutine serve blocks until process exit (the one-liner server)
#
# Server.serve() called in the main coroutine must block forever while the server
# keeps serving -- `al 'import http http.serve(...)'` is a complete static
# server. In-process we cannot observe "main blocked" (the test itself would
# hang), so this test spawns a child `al` process running a one-liner serve
# script, verifies it serves AND stays alive, then kills it.
import http
import os
import sys
import time
import fs

# POSIX-only harness: spawns the one-liner child via `sh -c ... & echo $!` and
# manages it with kill(1) — the os module has no spawn-with-pid API on Windows.
# The serve semantics themselves are platform-independent and covered on
# Windows by ut/http_serve at the native level.
if sys.platform == "windows" {
  <: "SKIP (POSIX-only): test_http_serve_main_blocking"
} else {

# Locate the al binary relative to this script (tests/http/<name>.al).
script = sys.argv[0]
root = script.replace("/tests/http/test_http_serve_main_blocking.al", "")
alBin = root + "/output/bin/al"

# Pick a pid-derived port to avoid collisions between consecutive runs.
port = 19800 + (os.pid() % 100)

# Known file the static-dir child will serve (static dir "/" may 404).
probeFile = "/tmp/al_test_oneliner_probe_" + str(os.pid()) + ".html"
fs.writeFile(probeFile, "one-liner-ok")

# Child: one-line main-blocking static server (the one-liner use case,
# expressed with the http.server + staticFile handler recipe).
childScript = "/tmp/al_test_serve_oneliner_" + str(os.pid()) + ".al"
fs.writeFile(childScript, "import http\nimport fs\nhttp.server(\"127.0.0.1\", " + str(port) + ", function(req) { return http.staticFile(req, \"/tmp\") }).serve()\n")

# Spawn the child in the background; `echo $!` prints the child's pid.
cmd = "sh -c '" + alBin + " " + childScript + " > /dev/null 2>&1 & echo $!'"
pidOut = os.popen(cmd)
childPid = int(pidOut)
assert(childPid > 0, "failed to spawn child server, got: '" + pidOut + "'")

# The child must still be alive (blocking in serve, not exited).
alive = os.system("kill -0 " + str(childPid))
assert(alive == 0, "child server should still be running right after spawn, kill -0 returned " + str(alive))

# Poll until the child's server responds (child binds + serves while blocked).
url = "http://127.0.0.1:" + str(port) + "/" + probeFile.replace("/tmp/", "")
served = false
deadline = time.timeNs() + 8000000000  # 8s
while time.timeNs() < deadline {
    try {
        resp = http.get(url)
        if resp.status == 200 && resp.body == "one-liner-ok" {
            served = true
            break
        }
    } catch e {
        # connection refused until the child binds; keep polling
    }
    time.sleep(0.2)
}
assert(served, "child one-liner server never responded on port " + str(port))

# Serving while blocked in main: the child must STILL be alive now.
alive = os.system("kill -0 " + str(childPid))
assert(alive == 0, "child server must stay alive while serving (blocked in main serve)")

# Cleanup: kill the child, verify it is gone.
os.system("kill " + str(childPid))
time.sleep(0.5)
alive = os.system("kill -0 " + str(childPid))
assert(alive != 0, "child server should have been killed")

fs.removeFile(childScript)
fs.removeFile(probeFile)

<: "PASS: main-blocking one-liner serve (spawn, serve, alive, kill)"
}
