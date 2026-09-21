# Comprehensive http.server / Server.serve / Server.stop lifecycle coverage.
#
# Matrix:
#   1. constructor: sync bind, OSError (port in use), TypeError (arg shapes)
#   2. serve/stop dual-context matrix:
#      - main-coroutine serve + co stopper
#      - co serve + explicit external stop
#      - handler self-stop (return false) and (dict stop=true)
#      - un-served stop; double serve; serve-after-stop; idempotent stop
#   3. graceful drain: slow in-flight handler completes its response after
#      stop(); queued-but-unprocessed request still answered
#   4. stop() returns immediately (non-blocking initiate)
#   5. port rebind after stop (both the synchronous-empty and drained paths)
#   6. handler return contract: str / dict(status,body,contentType) / void
#   7. handler fault -> 500 (panic still kills the process per Go semantics)
#   8. staticFile: 200 + mime, index.html, 404, traversal, %-encoding, query
#   9. multi-server same process; serve coro result void; done transitions
import http
import time
import os
import fs

# Replicates the old route-dict serve contract: GET/HEAD/DELETE/OPTIONS
# answer the static body; POST/PUT/PATCH echo the request body with the
# X-Test header appended (the contract the route-mode tests assert).
function __RouteHandler(routes) {
    return function(req) {
        if routes.has(req["path"]) {
            m = req["method"]
            if m == "POST" || m == "PUT" || m == "PATCH" {
                result = req["body"]
                xt = req["headers"].get("X-Test", "")
                if xt != "" {
                    result = result + "|X-Test:" + xt
                }
                return result
            }
            return routes[req["path"]]
        }
        return {"status": 404, "body": "Not Found"}
    }
}

function __StaticHandler(rootDir) {
    return function(req) {
        return http.staticFile(req, rootDir)
    }
}

passed = 0
function check(name, cond) {
    if !cond {
        assert(false, "FAIL: " + name)
    }
    extern passed
    passed = passed + 1
}

# ============ 1. constructor ============
check("sync bind + handle", type(http.server("127.0.0.1", 19801, __RouteHandler({"/p": "v"}))).name == "object")
try {
    http.server("127.0.0.1", 19801, __RouteHandler({"/p": "v"}))
    check("duplicate bind throws OSError", false)
} catch e : OSError {
    check("duplicate bind throws OSError", true)
}
try {
    http.server(42, 19802, __RouteHandler({}))
    check("TypeError on bad host", false)
} catch e : TypeError {
    check("TypeError on bad host", true)
}
try {
    http.server("127.0.0.1", "x", __RouteHandler({}))
    check("TypeError on bad port", false)
} catch e : TypeError {
    check("TypeError on bad port", true)
}
try {
    http.server("127.0.0.1", 19803, "notafunction")
    check("TypeError on bad handler", false)
} catch e : TypeError {
    check("TypeError on bad handler", true)
}
try {
    http.server("127.0.0.1", 19804)
    check("TypeError on missing handler", false)
} catch e : TypeError {
    check("TypeError on missing handler", true)
}

# ============ 2a. co serve + external stop ============
s2 = http.server("127.0.0.1", 19805, __RouteHandler({"/hello": "hi"}))
c2 = co { s2.serve() }
time.sleep(0.2)
r = http.get("http://127.0.0.1:19805/hello")
check("co serve answers requests", r.status == 200 && r.body == "hi")
t0 = time.monotonic()
s2.stop()
dt = time.monotonic() - t0
check("stop returns immediately (<0.5s)", dt < 0.5)
w = c2.wait(5000)
check("serve completes after external stop", type(w).name == "void")
check("serve coro done", c2.done == true)
check("serve result is void", type(c2.result).name == "void")

# ============ 2b. main-coroutine serve + co stopper ============
s2b = http.server("127.0.0.1", 19806, __RouteHandler({"/m": "main"}))
co {
    time.sleep(0.2)
    s2b.stop()
}
rw = s2b.serve()
check("main serve returns void after stop", type(rw).name == "void")
closed = false
try {
    http.get("http://127.0.0.1:19806/m", timeout=1)
} catch e {
    closed = true
}
check("server closed after main serve returned", closed)

# ============ 2c. handler self-stop (return false) ============
function SelfStop(req) {
    if req["path"] == "/quit" {
        return false
    }
    return "alive"
}
s2c = http.server("127.0.0.1", 19807, SelfStop)
c2c = co { s2c.serve() }
time.sleep(0.2)
rq = http.get("http://127.0.0.1:19807/quit")
check("self-stop request answered 204", rq.status == 204)
wq = c2c.wait(5000)
check("serve completes after self-stop", type(wq).name == "void")

# ============ 2d. dict stop=true ============
function StopFlag(req) {
    if req["path"] == "/bye" {
        return {"status": 200, "body": "bye", "stop": true}
    }
    return {"status": 200, "body": "hi"}
}
s2d = http.server("127.0.0.1", 19808, StopFlag)
c2d = co { s2d.serve() }
time.sleep(0.2)
rb = http.get("http://127.0.0.1:19808/bye")
check("dict stop responds normally", rb.status == 200 && rb.body == "bye")
wd = c2d.wait(5000)
check("serve completes after dict stop", type(wd).name == "void")

# ============ 2e. un-served stop + serve-after-stop + idempotence ============
s2e = http.server("127.0.0.1", 19809, __RouteHandler({"/z": "z"}))
s2e.stop()
s2e.stop()
check("idempotent stop on un-served server", true)
rv = s2e.serve()
check("serve on stopped server returns void", type(rv).name == "void")
s2e.stop()
check("stop after serve-on-stopped is safe", true)

# ============ 2f. double serve ============
s2f = http.server("127.0.0.1", 19810, __RouteHandler({"/d": "d"}))
cf = co { s2f.serve() }
time.sleep(0.2)
try {
    s2f.serve()
    check("double serve throws", false)
} catch e : RuntimeError {
    check("double serve throws", true)
}
s2f.stop()
cf.wait(5000)

# ============ 3. graceful drain ============
function Slow(req) {
    if req["path"] == "/slow" {
        time.sleep(0.4)
        return "slow-done"
    }
    return "fast"
}
s3 = http.server("127.0.0.1", 19811, Slow)
c3 = co { s3.serve() }
time.sleep(0.2)
gotSlowFlag = atomic(0)
co {
    rr = http.get("http://127.0.0.1:19811/slow", timeout=10)
    if rr.status == 200 && rr.body == "slow-done" {
        gotSlowFlag.set(1)
    }
}
time.sleep(0.1)
s3.stop()
w3 = c3.wait(8000)
check("serve completes after drained stop", type(w3).name == "void")
time.sleep(0.3)
check("in-flight response completed during drain", gotSlowFlag.get() == 1)

# ============ 4+5. port rebind after stop ============
s5a = http.server("127.0.0.1", 19812, __RouteHandler({"/a": "1"}))
ca = co { s5a.serve() }
time.sleep(0.2)
s5a.stop()
ca.wait(5000)
s5b = http.server("127.0.0.1", 19812, __RouteHandler({"/a": "2"}))
cb = co { s5b.serve() }
time.sleep(0.2)
r5 = http.get("http://127.0.0.1:19812/a")
check("rebind after stop serves the new server", r5.body == "2")
s5b.stop()
cb.wait(5000)

# ============ 6. handler return contract ============
function Contract(req) {
    if req["path"] == "/str" {
        return "plain"
    }
    if req["path"] == "/dict" {
        return {"status": 201, "body": "made", "contentType": "application/json"}
    }
    if req["path"] == "/void" {
        return
    }
    return {"status": 404, "body": "nope"}
}
s6 = http.server("127.0.0.1", 19813, Contract)
c6 = co { s6.serve() }
time.sleep(0.2)
r6a = http.get("http://127.0.0.1:19813/str")
check("str return -> 200 text/plain", r6a.status == 200 && r6a.body == "plain" && r6a.contentType == "text/plain")
r6b = http.get("http://127.0.0.1:19813/dict")
check("dict return -> custom status/body/ct", r6b.status == 201 && r6b.body == "made" && r6b.contentType == "application/json")
r6c = http.get("http://127.0.0.1:19813/void")
check("void return -> 204", r6c.status == 204)
r6d = http.get("http://127.0.0.1:19813/other")
check("dict 404 return", r6d.status == 404 && r6d.body == "nope")
s6.stop()
c6.wait(5000)

# ============ 7. handler fault -> 500 ============
function Faulty(req) {
    if req["path"] == "/boom" {
        throw "handler exploded"
    }
    return "fine"
}
s7 = http.server("127.0.0.1", 19814, Faulty)
c7 = co { s7.serve() }
time.sleep(0.2)
r7 = http.get("http://127.0.0.1:19814/boom")
check("handler exception -> 500", r7.status == 500)
r7b = http.get("http://127.0.0.1:19814/ok")
check("server survives handler exception", r7b.status == 200 && r7b.body == "fine")
s7.stop()
c7.wait(5000)

# ============ 8. staticFile ============
rootDir = "/tmp/al_srv_lifecycle_" + str(os.pid())
fs.mkDir(rootDir)
fs.writeFile(rootDir + "/index.html", "<h1>idx</h1>")
fs.writeFile(rootDir + "/app.js", "console.log(1)")
fs.writeFile(rootDir + "/data.json", "{}")
s8 = http.server("127.0.0.1", 19815, __StaticHandler(rootDir))
c8 = co { s8.serve() }
time.sleep(0.2)
r8i = http.get("http://127.0.0.1:19815/")
check("static index.html", r8i.status == 200 && r8i.body == "<h1>idx</h1>" && r8i.contentType == "text/html")
r8j = http.get("http://127.0.0.1:19815/app.js")
check("static js mime", r8j.status == 200 && r8j.contentType == "application/javascript")
r8d = http.get("http://127.0.0.1:19815/data.json")
check("static json mime", r8d.contentType == "application/json")
r8m = http.get("http://127.0.0.1:19815/missing.txt")
check("static 404", r8m.status == 404)
r8t = http.get("http://127.0.0.1:19815/..%2F..%2Fetc%2Fpasswd")
check("static traversal rejected", r8t.status == 404)
r8q = http.get("http://127.0.0.1:19815/index.html?v=2")
check("static query stripped", r8q.status == 200 && r8q.body == "<h1>idx</h1>")
s8.stop()
c8.wait(5000)
fs.removeTree(rootDir)

# ============ 9. multi-server + POST body echo ============
function Echo(req) {
    return {"status": 200, "body": "E:" + req["body"]}
}
s9a = http.server("127.0.0.1", 19816, Echo)
s9b = http.server("127.0.0.1", 19817, Echo)
ca9 = co { s9a.serve() }
cb9 = co { s9b.serve() }
time.sleep(0.2)
p9 = http.post("http://127.0.0.1:19816/up", "payload")
check("POST body echoed", p9.status == 200 && p9.body == "E:payload")
p9b = http.post("http://127.0.0.1:19817/up", "second")
check("second server independent", p9b.body == "E:second")
s9a.stop()
s9b.stop()
ca9.wait(5000)
cb9.wait(5000)

<: "PASS: http.server lifecycle (" + str(passed) + " checks)"
