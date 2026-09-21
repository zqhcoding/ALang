import http
import time

# --- handler recipes replacing the removed data serve modes (SPEC 12.3.3) ---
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

function __DefaultHandler(req) {
    return "Hello from ALang HTTP Server\n"
}

# Starts a background server: returns the Server handle (call .stop() to
# gracefully shut it down).
function __ServeBg(host, port, handler) {
    s = http.server(host, port, handler)
    co { s.serve() }
    return s
}


# Regression test for VM RunCoroUntilDone deadlock.
#
# The HTTP handler runs via ApiRunFunctionToCompletion -> RunCoroUntilDone.
# When the handler's final `return` lands exactly on the slice yield budget
# (kCoroYieldInterval = 100 instructions), the coroutine is saved SUSPENDED
# with only the root frame left. The next slice pops the root frame (0
# instructions) and completes it - but the loop only re-checks
# hf->state != CORO_DONE at the top, so it fell through to the I/O-wait
# branch and, with the client http.get coroutine WAITING, blocked in
# lang::RunEventLoop until the client's request timeout fired (~5s). The
# response never reached the client and http.get returned void.
#
# Fixed by breaking out of the RunCoroUntilDone loop as soon as hf is DONE.
#
# The handler is calibrated so the request-handling path totals exactly
# 100 instructions before the final `return`:
#   HandleRequest true branch = 25 instructions (a Jump skips one slot)
#   MakeCss                    = 3 + N instructions
#   => 25 + (3 + N) == 100  =>  N == 72
# With N=72 the bug reproduces (http.get returns void after ~5s); N=73 is
# fast. This depends on the compiler's exact instruction layout, so the test
# also asserts response content/correctness regardless of boundary alignment.

function MakeCss() {
    s = ""
    s = s + ".seg1{x:y}"
    s = s + ".seg2{x:y}"
    s = s + ".seg3{x:y}"
    s = s + ".seg4{x:y}"
    s = s + ".seg5{x:y}"
    s = s + ".seg6{x:y}"
    s = s + ".seg7{x:y}"
    s = s + ".seg8{x:y}"
    s = s + ".seg9{x:y}"
    s = s + ".seg10{x:y}"
    s = s + ".seg11{x:y}"
    s = s + ".seg12{x:y}"
    s = s + ".seg13{x:y}"
    s = s + ".seg14{x:y}"
    s = s + ".seg15{x:y}"
    s = s + ".seg16{x:y}"
    s = s + ".seg17{x:y}"
    s = s + ".seg18{x:y}"
    s = s + ".seg19{x:y}"
    s = s + ".seg20{x:y}"
    s = s + ".seg21{x:y}"
    s = s + ".seg22{x:y}"
    s = s + ".seg23{x:y}"
    s = s + ".seg24{x:y}"
    s = s + ".seg25{x:y}"
    s = s + ".seg26{x:y}"
    s = s + ".seg27{x:y}"
    s = s + ".seg28{x:y}"
    s = s + ".seg29{x:y}"
    s = s + ".seg30{x:y}"
    s = s + ".seg31{x:y}"
    s = s + ".seg32{x:y}"
    s = s + ".seg33{x:y}"
    s = s + ".seg34{x:y}"
    s = s + ".seg35{x:y}"
    s = s + ".seg36{x:y}"
    s = s + ".seg37{x:y}"
    s = s + ".seg38{x:y}"
    s = s + ".seg39{x:y}"
    s = s + ".seg40{x:y}"
    s = s + ".seg41{x:y}"
    s = s + ".seg42{x:y}"
    s = s + ".seg43{x:y}"
    s = s + ".seg44{x:y}"
    s = s + ".seg45{x:y}"
    s = s + ".seg46{x:y}"
    s = s + ".seg47{x:y}"
    s = s + ".seg48{x:y}"
    s = s + ".seg49{x:y}"
    s = s + ".seg50{x:y}"
    s = s + ".seg51{x:y}"
    s = s + ".seg52{x:y}"
    s = s + ".seg53{x:y}"
    s = s + ".seg54{x:y}"
    s = s + ".seg55{x:y}"
    s = s + ".seg56{x:y}"
    s = s + ".seg57{x:y}"
    s = s + ".seg58{x:y}"
    s = s + ".seg59{x:y}"
    s = s + ".seg60{x:y}"
    s = s + ".seg61{x:y}"
    s = s + ".seg62{x:y}"
    s = s + ".seg63{x:y}"
    s = s + ".seg64{x:y}"
    s = s + ".seg65{x:y}"
    s = s + ".seg66{x:y}"
    s = s + ".seg67{x:y}"
    s = s + ".seg68{x:y}"
    s = s + ".seg69{x:y}"
    s = s + ".seg70{x:y}"
    s = s + ".seg71{x:y}"
    s = s + ".seg72{x:y}"
    return s
}

function HandleRequest(req) {
    p = req["path"]
    m = req["method"]
    if m == "GET" && p == "/style.css" {
        wm = MakeCss()
        return {"status": 200, "body": wm, "contentType": "text/css"}
    }
    return {"status": 404, "body": "nf", "contentType": "text/plain"}
}

function ServeTask() {
    __srv1 = http.server("127.0.0.1", 18998, HandleRequest)
    co { __srv1.serve() }
}

co ServeTask()
time.sleep(0.1)

t0 = time.timeMs()
result = http.get("http://127.0.0.1:18998/style.css")
elapsed = time.timeMs() - t0
expected = MakeCss()
assert(result.body == expected)
assert(elapsed < 3000)
<: "PASS: css handler returned in " + str(elapsed) + "ms len=" + str(result.body.len)