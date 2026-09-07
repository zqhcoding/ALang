#!al
# SPEC §13.7: dual-mode blocking I/O semantics -- same function, blocking
# behavior decided by the calling context (main coroutine vs co).
import http
import time

# --- Setup: background route server (co serve parks the serve coroutine) ---
co http.serve("127.0.0.1", 19140, {"/hello": "dual-mode-ok"})
time.sleep(0.2)

# --- Claim 1: main coroutine cooperatively blocks until the response ---
r = http.get("http://127.0.0.1:19140/hello")
assert(type(r).name == "object", "main-context http.get should return Response, got: " + type(r).name)
assert(r.body == "dual-mode-ok", "main get body: '" + r.body + "'")

# --- Claim 2: co context yields; main coroutine keeps running meanwhile ---
progress = 0
function Fetch() {
    return http.get("http://127.0.0.1:19140/hello")
}
function Bump() {
    extern progress
    for i : range(20) {
        progress = progress + 1
        time.sleep(0.001)
    }
}
cf = co Fetch()
cb = co Bump()
bumped = cb.result
assert(progress >= 20, "sibling co should progress while fetch co is parked, got " + str(progress))
resp = cf.result
assert(resp.body == "dual-mode-ok", "co fetch body: '" + resp.body + "'")

# --- Claim 3: serve is 全阻塞 in co (never completes) while main continues ---
sv = co http.serve("127.0.0.1", 19141, {"/x": "y"})
time.sleep(0.2)
assert(type(sv).name == "coro", "co http.serve returns a coroutine handle")
assert(sv.done == false, "serve coroutine stays WAITING (never completes)")
rx = http.get("http://127.0.0.1:19141/x")
assert(rx.body == "y", "background serve should answer while main continues")

<: "PASS: §13.7 dual-mode blocking I/O semantics"
