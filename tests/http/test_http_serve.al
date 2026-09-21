import http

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


# http.serve default mode (no arg): serves "Hello from ALang HTTP Server" on /.
# Via co the server runs in the background; there is no handle (http.close
# was removed -- server lives until process exit).
__srv1 = http.server("127.0.0.1", 18997, __DefaultHandler)
co { __srv1.serve() }

function Fetch() {
    return http.get("http://127.0.0.1:18997/")
}
c = co Fetch()
s = c.result
<: s.body

assert(type(s).name == "object")
<: "PASS"
