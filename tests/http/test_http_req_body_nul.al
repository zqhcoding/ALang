#!al
# Guard: the http server handler's req["body"] must carry the full binary
# request body. The client and wire paths were fixed for NUL fidelity, but the
# handler-side body construction still truncates at the first NUL byte.
import http
import json

srv = http.server("127.0.0.1", 18471, function(req) {
    b = req["body"]
    return json.stringify({"len": str(b.len), "tail": str(b.contains("end"))})
})
r = http.post("http://127.0.0.1:18471/", "up" + chr(0) + "load" + chr(0) + "end")
srv.stop()
d = json.parse(str(r.body))
assert(d["len"] == "11", "handler saw a truncated body: len=" + d["len"])
assert(d["tail"] == "true", "handler body lost the tail after the first NUL")
println("PASS http handler body nul")
