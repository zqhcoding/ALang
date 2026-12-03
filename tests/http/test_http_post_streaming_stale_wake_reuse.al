import http
import time

# Regression: a chunk wake arriving while the fetching coroutine is RUNNING
# (mid-drain of the previous chunks) is staged by the VM with the raw request
# context pointer; once the stream completes and the context is freed, that
# staged entry must not replay against a future wait whose context reuses the
# freed address (freed memory delivered as resumeContext). The module revokes
# its staged wakes at context-free time; this probe bursts chunks with no
# pacing (so wakes pile up while the client drains), ends the stream, and
# immediately starts the next request - looped so the allocator reuses
# context addresses across iterations. Every iteration asserts the response
# body and delivered chunks exactly match its own token set, so any stale
# delivery (a foreign chunk, a misdelivered resume) fails loudly.

function Handle(req) {
    path = req["path"]
    if path.contains("/burst") {
        st = req["stream"]
        # The iteration index rides in the query ("/burst?it=N") and req["query"]
        # carries it after the path/query split ("it=N" -> slice(3) -> N); the
        # writer coroutine streams that iteration's token set on ITS OWN stream.
        it = int(req["query"].slice(3))
        co {
            for j : range(8) {
                st.write("it" + str(it) + "-c" + str(j))
            }
            st.end()
        }
        return {"stream": true, "contentType": "text/event-stream"}
    }
    return "ok"
}

function ServeTask() {
    __srv = http.server("127.0.0.1", 19017, Handle)
    co { __srv.serve() }
}
co ServeTask()
time.sleep(0.3)

_state = {"chunks": [], "it": -1}

function Cb(chunk) {
    extern _state
    _state["chunks"].push(chunk)
    # Burn slice time WITHOUT parking (a sleep inside a chunk callback runs
    # inside a nested native call and would refuse to yield): the burst of
    # server writes keeps posting wakeups while this coroutine is RUNNING,
    # which is the window the VM stages those wakeups in.
    spin = 0
    while spin < 400000 {
        spin += 1
    }
    return true
}

function Fetch(i) {
    extern _state
    return http.post("http://127.0.0.1:19017/burst?it=" + str(i), "x", {}, Cb)
}

iterations = 40
for i : range(iterations) {
    _state["chunks"] = []
    _state["it"] = i

    # Expected tokens: chunk j carries "it<i>-c<j>". The writer streams the
    # burst back-to-back (no pacing) so several wakeups post while the client
    # coroutine is still draining the first chunks.
    tokens = []
    for j : range(8) {
        tokens.push("it" + str(i) + "-c" + str(j))
    }

    fetchCo = co Fetch(i)
    r = fetchCo.wait(20000)
    assert(type(r).name == "object", "it" + str(i) + ": expected a Response, got " + type(r).name)
    assert(r.status == 200, "it" + str(i) + ": expected status 200, got " + str(r.status))
    # The server SSE-frames each write (event:/data:), so exact body equality
    # is out - assert every token of THIS iteration arrived and no token of
    # any OTHER iteration leaked in (the stale-delivery fingerprint).
    for t : tokens {
        assert(r.body.contains(t), "it" + str(i) + ": token missing: " + t)
    }
    for other : range(iterations) {
        if other == i {
            continue
        }
        assert(!r.body.contains("it" + str(other) + "-c"), "it" + str(i) + ": foreign body data from it" + str(other))
    }
    assert(_state["chunks"].len >= 1, "it" + str(i) + ": no chunks delivered")
    for c : _state["chunks"] {
        sc = str(c)
        assert(sc.contains("it" + str(i) + "-c"), "it" + str(i) + ": foreign chunk [" + str(c) + "] delivered")
    }
}

<: "stale-wake-reuse: " + str(iterations) + " iterations clean"
