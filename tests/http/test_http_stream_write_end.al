# Test the per-request stream handle semantics - SPEC 12.3.3.
# The handler writes through req["stream"]: writes issued before the
# {stream:true} return is applied are buffered and flushed in order; writes
# after end() throw OSError; end() is idempotent. The handler records the
# post-end write outcome in shared state; the client asserts both the stream
# transcript and the recorded outcome.
import http
import time

semState = {"lateThrew": false}

function SemWriter(st) {
    extern semState
    # 1) A write issued right away (possibly before the stream is started by
    #    the {stream:true} return) must arrive.
    st.write("early|")
    # 2) end() then write(): the late write must throw OSError.
    st.end()
    threw = false
    try {
        st.write("late")
    } catch e {
        threw = type(e).name == "OSError"
    }
    semState["lateThrew"] = threw
    # 3) end() again is idempotent (no throw).
    st.end()
}

function HandleRequest(req) {
    path = req["path"]
    if path == "/sem" {
        co {
            SemWriter(req["stream"])
        }
        return {"stream": true, "contentType": "text/event-stream; charset=utf-8"}
    }
    if path == "/plain" {
        # The stream handle stays unused: a plain response closes the request,
        # so any late stream write would throw (same writeClosed path as end).
        return "plain body"
    }
    return "Fallback"
}

function ServeTask() {
    __srv1 = http.server("127.0.0.1", 19004, HandleRequest)
    co { __srv1.serve() }
}

co ServeTask()
time.sleep(0.2)

# 1) Semantics: pre-start write delivered in order; post-end write threw.
function FetchSem() {
    return http.get("http://127.0.0.1:19004/sem")
}
r1 = (co FetchSem()).wait(10000)
assert(r1.body.contains("early"), "pre-start write delivered, got [" + r1.body + "]")
assert(!r1.body.contains("late"), "post-end write must not reach the client")
assert(semState["lateThrew"] == true, "write after end must throw OSError")

# 2) Plain response with an unused stream handle stays a plain response.
r2 = http.get("http://127.0.0.1:19004/plain")
assert(r2.body == "plain body", "plain response intact, got [" + r2.body + "]")

<: "PASS"
