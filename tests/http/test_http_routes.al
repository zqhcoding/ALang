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


# http.serve is dual-mode full-blocking: called via co it parks the serve
# coroutine and serves in the background; the server lives until process exit
# (http.close was removed -- no server handle).
__srv1 = http.server("127.0.0.1", 18998, __RouteHandler({"/hello": "Hello World!", "/about": "About ALang"}))
co { __srv1.serve() }

function FetchHello() {
    return http.get("http://127.0.0.1:18998/hello")
}
c1 = co FetchHello()
<: c1.result.body
assert(c1.result.body == "Hello World!")

function FetchAbout() {
    return http.get("http://127.0.0.1:18998/about")
}
c2 = co FetchAbout()
<: c2.result.body
assert(c2.result.body == "About ALang")

<: "PASS"
