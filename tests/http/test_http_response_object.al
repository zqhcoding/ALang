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


# Route mode server
routes = {"/get": "GET response", "/post": "POST echo"}
# Background servers (co form; no handle -- http.close was removed)
__srv1 = http.server("127.0.0.1", 19201, __RouteHandler(routes))
co { __srv1.serve() }
time.sleep(0.5)

function Fetch() {
  return http.get("http://127.0.0.1:19201/get")
}

c = co Fetch()
r = c.result
print("type:", type(r).name)
print("body:", r.body)
print("status:", r.status)
print("ok:", r.ok)
print("contentType:", r.contentType)
print("headers type:", type(r.headers).name)
print("headers len:", r.headers.len)
bytes_data = r.bytes()
print("bytes type:", type(bytes_data).name)
print("bytes len:", bytes_data.len)

# Test .json() method - set up a JSON endpoint
import json
import fs



fs.writeFile("/tmp/test_http_resp_obj.json", json.stringify({"msg": "hi", "n": 42}))
fs.writeFile("/tmp/test_http_resp_obj.txt", "plain text")

# Static file server
__srv2 = http.server("127.0.0.1", 19202, __StaticHandler("/tmp"))
co { __srv2.serve() }
time.sleep(0.5)

function FetchJson() {
  return http.get("http://127.0.0.1:19202/test_http_resp_obj.json")
}
cj = co FetchJson()
rj = cj.result
print("---JSON---")
print("status:", rj.status)
print("contentType:", rj.contentType)
parsed = rj.json()
print("json type:", type(parsed).name)
print("json.msg:", parsed["msg"])
print("json.n:", parsed["n"])

fs.removeFile("/tmp/test_http_resp_obj.json")
fs.removeFile("/tmp/test_http_resp_obj.txt")
print("PASS")
