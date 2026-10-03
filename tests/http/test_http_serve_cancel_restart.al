# Regression: Server.serve() parked the serving coroutine with
# CoroBlockWithCleanup (no abandon hook), so cancelling the serve coroutine
# left serveCtx/serveCoro live in the server object - stop() then unblocked
# the dead coroutine, a second serve() on the same server was rejected with
# "already being served" instead of the stopped-server void contract, and
# the listener was never closed (the port stayed bound). Cancelling a serve
# must act as an implicit graceful stop: the serving marker is released,
# accept closes, in-flight requests drain, the port is freed for rebinding,
# and a later serve() follows the stopped-server contract (returns void).
import http
import time

function H(req) {
    return "ok"
}

s = http.server("127.0.0.1", 19890, H)

# Serve in a coroutine; verify it answers, then cancel the serve.
c = co { s.serve() }
time.sleep(0.2)
r = http.get("http://127.0.0.1:19890/", timeout=2)
assert(r.status == 200 && r.body == "ok", "serve answers before cancel")
assert(c.state == "waiting", "serve coroutine parked, state=" + c.state)

c.cancel()
try {
    c.result
    assert(false, "cancelled serve must fault")
} catch e {
    assert(type(e).name == "CancelledError", "cancel class: " + type(e).name)
}

# stop() after a cancelled serve is a clean no-op (no wake of the dead
# coroutine - the handle is kept alive here so a stale unblock would hit a
# DONE frame; ASan catches the freed-frame variant once the handle drops).
s.stop()

# The cancelled server follows the stopped-server contract: serve() returns
# void instead of throwing "already being served".
c2 = co { s.serve() }
w2 = c2.wait(3000)
assert(type(w2).name == "void", "serve on cancelled server returns void (stopped contract)")
assert(c2.done == true, "second serve completed")

# The port must be free: a fresh server rebinds and answers.
sNew = http.server("127.0.0.1", 19890, H)
c3 = co { sNew.serve() }
time.sleep(0.2)
r2 = http.get("http://127.0.0.1:19890/", timeout=2)
assert(r2.status == 200 && r2.body == "ok", "port rebindable after cancelled serve")
assert(c3.state == "waiting", "rebound serve parked, state=" + c3.state)

# Clean shutdown of the rebound server.
sNew.stop()
c3.wait(3000)
assert(c3.done == true, "rebound serve stopped cleanly")

<: "PASS test_http_serve_cancel_restart"
