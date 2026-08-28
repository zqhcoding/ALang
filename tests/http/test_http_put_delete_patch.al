import http
import time

function HandleAllMethods(req) {
    m = req["method"]
    p = req["path"]
    b = req["body"]
    if p == "/echo" {
        return m + ": " + b
    }
    if p == "/status" {
        return m + " OK"
    }
    return "unknown method: " + m
}

function ServeTask() {
    http.serve("127.0.0.1", 19101, HandleAllMethods)
}

co ServeTask()
time.sleep(0.2)

# Test 1: GET — verify existing
r1 = http.get("http://127.0.0.1:19101/status")
assert(r1.body == "GET OK", "GET: got '" + r1.body + "'")

# Test 2: PUT with body
r2 = http.put("http://127.0.0.1:19101/echo", "put_body")
assert(r2.body == "PUT: put_body", "PUT: got '" + r2.body + "'")

# Test 3: DELETE (no body)
r3 = http.delete("http://127.0.0.1:19101/status")
assert(r3.body == "DELETE OK", "DELETE: got '" + r3.body + "'")

# Test 4: PATCH with body
r4 = http.patch("http://127.0.0.1:19101/echo", "patch_body")
assert(r4.body == "PATCH: patch_body", "PATCH: got '" + r4.body + "'")

# Test 5: HEAD (no body per HTTP spec — returns void/empty)
r5 = http.head("http://127.0.0.1:19101/status")
<: "HEAD returned typ=" + str(type(r5).name)

# Test 6: OPTIONS (no body)
r6 = http.options("http://127.0.0.1:19101/status")
assert(r6.body == "OPTIONS OK", "OPTIONS: got '" + r6.body + "'")

# Test 7: PUT with headers
r7 = http.put("http://127.0.0.1:19101/echo", "data",
              {"Content-Type": "text/plain", "X-Custom": "test"})
assert(r7.body == "PUT: data", "PUT with headers: got '" + r7.body + "'")

# Test 8: PATCH with headers
r8 = http.patch("http://127.0.0.1:19101/echo", "patch_data",
                {"Content-Type": "application/json"})
assert(r8.body == "PATCH: patch_data", "PATCH with headers: got '" + r8.body + "'")

# Test 9: DELETE with headers
r9 = http.delete("http://127.0.0.1:19101/status",
                 {"Accept": "application/json"})
assert(r9.body == "DELETE OK", "DELETE with headers: got '" + r9.body + "'")

# Test 10: Verify GET still works alongside new methods
r10 = http.get("http://127.0.0.1:19101/echo")
assert(r10.body == "GET: ", "GET empty body: got '" + r10.body + "'")

<: "PASS"
