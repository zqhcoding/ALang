import http
import time
import fs

# Repro for: http.serve (handler-function form) deadlocks the VM when the
# handler performs async native I/O such as fs.readFile.
#
# Symptom (broken): the POST to the handler never completes; the server never
# responds. If no timeout were set, the VM would hang forever.
# Expected (fixed): the handler returns the file contents and the client POST
# receives them.
#
# The client uses an explicit timeout so the test fails cleanly (with a
# diagnostic) instead of hanging when the bug is present.

response = fs.readFile("tests/http/test_http_serve_handler_fsread.al")

function HandleRequest(req) {
    p = req["path"]
    if p == "/read" {
        # Handler does async native I/O (fs.readFile dispatches to a background
        # worker and yields the coroutine).
        return fs.readFile("tests/http/test_http_serve_handler_fsread.al")
    }
    return "Fallback"
}

function ServeTask() {
    http.serve("127.0.0.1", 19015, HandleRequest)
}

co ServeTask()
time.sleep(0.3)

function DoPost() {
    return http.post("http://127.0.0.1:19015/read", "x", {}, timeout=2)
}

c = co DoPost()
r = c.result

if r == void {
    <: "FAIL: POST to handler with fs.readFile returned void (server deadlocked, timeout fired)"
    exit(1)
}

if r.body != response {
    <: "FAIL: POST returned unexpected body len=" + str(len(r.body))
    exit(1)
}

<: "PASS"
exit(0)
