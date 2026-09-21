# BUG REPRO: http.post chunkCb loses the Response return value on the SSE
# path (and on the callback-abort path)
#
# Description:
#   `http.post(url, body, headers, chunkCb=fn, ...)` must return a Response
#   object in every mode (spec sec.12.3.3: `(str, str[, dict[, fn[, num[, num]]]])
#   -> Response`, "返 Response 对象"; for a callback returning false:
#   "立即中止流，http.post 返 Response（body 为已接收的部分）").
#
#   Root cause (confirmed):
#   - libhv servers omit Content-Length for `text/event-stream` responses
#     (HttpMessage::FillContentLength skips it for TEXT_EVENT_STREAM) and keep
#     the connection alive, so the client parser never reaches
#     message-complete; http_client_send only ends via the recv idle timeout.
#     The worker treated that nonzero return as a request failure (errorMsg),
#     and the resume path turned any errorMsg into void.
#   - The resume path returned void on the callback-abort path outright, and
#     the worker only captured status/headers after http_client_send returned,
#     so the abort path had no status to build a Response from.
#
#   Covered scenarios (all must return/see a proper Response):
#     1. control: no chunkCb, application/json -> Response
#     2. chunkCb + application/json -> Response (complete field checks)
#     3. chunkCb + text/event-stream (LLM SSE shape, keep-alive, no
#        Content-Length) -> Response with full body + contentType (was void)
#     4. same SSE shape inside a coroutine (freeloop production shape)
#     5. chunkCb delivers every body byte for the SSE response
#     6. callback abort (returns false) on a multi-chunk (>recvbuf) body ->
#        Response whose body is the delivered prefix only, status 200 (was
#        void); trailing queued chunks must NOT be delivered to chunkCb
#     7. chunkCb throwing propagates the exception to the http.post caller
#
#   Self-contained: stdlib only (http/json/time); mock server runs in-process.

import http
import json
import time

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


PORT = 8467

PASS = 0
FAIL = 0

function check(name, cond) {
    extern PASS
    extern FAIL
    if cond {
        PASS = PASS + 1
        <: "  PASS: " + name + "\n"
    } else {
        FAIL = FAIL + 1
        <: "  FAIL: " + name + "\n"
    }
}

JSON_RESP = {"body": "{\"choices\":[{\"delta\":{\"content\":\"hi\"}}]}", "contentType": "application/json"}
SSE_RESP = {"body": "data: {\"choices\":[{\"delta\":{\"content\":\"hi\"}}]}\n\ndata: [DONE]\n\n", "contentType": "text/event-stream"}

# Exception-safe inspectors: a polluted result slot can hold ANY value, so
# reading .status/.body on it may itself throw (the production crash shape
# "expected object slot for LoadAttr, got: bool"). These turn every mismatch
# shape into a comparable string instead of aborting the run.

function StatusOf(resp) {
    try {
        if resp == void || type(resp).name != "object" {
            return -1
        }
        return resp.status
    } catch e {
        return -1
    }
}

function StreamBodyCheck(resp, mode, want) {
    try {
        if resp == void || type(resp).name != "object" {
            return "type:" + type(resp).name
        }
        b = resp.body
        if mode == "eq" {
            if b == want {
                return "ok"
            }
            return "body-mismatch len=" + str(b.len)
        }
        if mode == "prefix" {
            if b.len > 0 && b.len < want.len && want.startsWith(b) {
                return "ok"
            }
            return "prefix-mismatch len=" + str(b.len)
        }
        return "bad-mode"
    } catch e {
        return "throw:" + str(e)
    }
}

# Multi-chunk SSE body: well above the client's 1024-byte recv buffer so the
# parser produces several on_body chunks (needed for the partial-abort check).
BIG_BODY = ""
i = 0
while i < 160 {
    BIG_BODY = BIG_BODY + "data: {\"n\":" + str(i) + "} payload payload payload\n\n"
    i = i + 1
}
BIG_RESP = {"body": BIG_BODY, "contentType": "text/event-stream"}

__srv = http.server("127.0.0.1", PORT, function(req) {
    b = {}
    try {
        b = json.parse(req.get("body", "{}"))
    } catch e {
        b = {}
    }
    ct = b.get("ct", "json")
    if ct == "sse" {
        return SSE_RESP
    }
    if ct == "big" {
        return BIG_RESP
    }
    return JSON_RESP
})
co { __srv.serve() }
time.sleep(0.5)

URL = %"http://127.0.0.1:{PORT}/x"
HDRS = {"Content-Type": "application/json"}

# --- Control 1: no chunkCb (plain application/json) ---
r0 = http.post(URL, json.stringify({"ct": "json"}), HDRS, timeout=1)
check("control: no chunkCb returns Response", r0 != void && type(r0).name == "object")

# --- Control 2: chunkCb + application/json content type ---
r1 = http.post(URL, json.stringify({"ct": "json"}), HDRS, chunkCb=function(c) { return true }, timeout=1)
check("json content type + chunkCb returns Response", r1 != void && type(r1).name == "object")
check("json chunkCb Response fields (status/body/contentType)",
      r1 != void && r1.status == 200 && r1.body == JSON_RESP["body"] && r1.contentType == "application/json")

# --- Case 1: chunkCb + text/event-stream content type (LLM SSE shape) ---
r2 = http.post(URL, json.stringify({"ct": "sse"}), HDRS, chunkCb=function(c) { return true }, timeout=1)
check("sse content type + chunkCb returns Response", r2 != void && type(r2).name == "object")
if r2 == void || type(r2).name != "object" {
    <: %"    observed: resp==void -> {str(r2 == void)}, type name -> {str(type(r2).name)}\n"
}
check("sse chunkCb Response fields (status/body/contentType)",
      r2 != void && r2.status == 200 && r2.body == SSE_RESP["body"] && r2.contentType == "text/event-stream")

# --- Case 1b: chunkCb must see every body byte of the SSE response ---
delivered = ""
function Collect(c) {
    extern delivered
    delivered = delivered + c
    return true
}
r2b = http.post(URL, json.stringify({"ct": "sse"}), HDRS, chunkCb=Collect, timeout=1)
check("sse chunkCb delivers the full body via chunks",
      r2b != void && delivered == SSE_RESP["body"])

# --- Case 2: same SSE shape inside a coroutine (freeloop production shape) ---
function StreamedSse() {
    resp = http.post(URL, json.stringify({"ct": "sse"}), HDRS, chunkCb=function(c) { return true }, timeout=1)
    if resp == void {
        return "void"
    }
    if type(resp).name != "object" {
        return "bad-type:" + type(resp).name
    }
    if resp.contentType != "text/event-stream" {
        return "bad-ct:" + resp.contentType
    }
    return "object-ok"
}
c = co StreamedSse()
r3 = c.result
check("sse content type + coroutine context", r3 == "object-ok")
if r3 != "object-ok" {
    <: %"    observed: {r3}\n"
}

# --- Case 3: callback abort (returns false) on a multi-chunk body ---
# chunkCb must see exactly the first chunk, and http.post must return the
# partial Response: status 200, body = the delivered prefix (spec sec.12.3.3),
# without the trailing queued chunks.
abortChunks = 0
function OnFirstAbort(c) {
    extern abortChunks
    abortChunks = abortChunks + 1
    return false
}
r4 = http.post(URL, json.stringify({"ct": "big"}), HDRS, chunkCb=OnFirstAbort, timeout=1)
check("callback abort returns partial Response", r4 != void && type(r4).name == "object")
if r4 == void || type(r4).name != "object" {
    <: %"    observed: resp==void -> {str(r4 == void)}, type name -> {str(type(r4).name)}\n"
}
check("callback abort Response status is the real HTTP status", r4 != void && r4.status == 200)
check("callback abort Response body is the delivered prefix only",
      r4 != void && r4.body.len > 0 && r4.body.len < BIG_BODY.len && BIG_BODY.startsWith(r4.body))
check("callback abort delivers exactly one chunk to chunkCb", abortChunks == 1)
abortLen = -1
if r4 != void && type(r4).name == "object" {
    abortLen = r4.body.len
}
<: %"    (abort delivered bodyLen={str(abortLen)} of {str(BIG_BODY.len)}, chunkCb calls={str(abortChunks)})\n"

# --- Case 4: chunkCb throwing propagates to the http.post caller ---
threw = false
try {
    http.post(URL, json.stringify({"ct": "json"}), HDRS, chunkCb=function(c) { throw "cb-boom" }, timeout=1)
} catch e {
    threw = true
}
check("chunkCb exception propagates to the caller", threw)

# --- Case 5: exception thrown AND CAUGHT inside the chunkCb execution ---
# (agent/freeloop production shape: the callback broadcasts events; a
# listener raises KeyError; the dispatcher's try/catch swallows it and the
# callback returns normally.) The http.post result must still be the
# Response object. Bug: the callback's return value (bool true) leaks into
# the http.post result slot, so resp.body dies with "expected object slot
# for LoadAttr, got: bool" -- killing every streamed tool-call turn
# (agent/freeloop/pty/repro_vm_loadattr.al).
_dispatch = {"fns": [], "n": 0}

function _Register(fn) {
    extern _dispatch
    _dispatch["n"] = _dispatch["n"] + 1
    _dispatch["fns"].append(fn)
}

_Register(function(ev) {
    d = {}
    return d["missing_key"]
})

function OnChunkCaught(chunk) {
    extern _dispatch
    for fn : _dispatch["fns"] {
        try {
            fn(1)
        } catch e {
            s = "Event listener failed: " + str(e)
        }
    }
    return true
}

r5 = http.post(URL, json.stringify({"ct": "sse"}), HDRS, chunkCb=OnChunkCaught, timeout=5)
check("exception caught inside chunkCb: returns Response", r5 != void && type(r5).name == "object")
if r5 == void || type(r5).name != "object" {
    <: %"    observed: resp==void -> {str(r5 == void)}, type name -> {str(type(r5).name)}\n"
}
r5b = void
try {
    r5b = r5.body.len
} catch e {
    r5b = void
}
check("exception caught inside chunkCb: .body readable", r5b != void)

# Same shape inside a coroutine (freeloop runs the stream in a co).
function StreamedCaught() {
    resp = http.post(URL, json.stringify({"ct": "sse"}), HDRS, chunkCb=OnChunkCaught, timeout=5)
    return type(resp).name
}
c5 = co StreamedCaught()
check("exception caught inside chunkCb: coroutine context", c5.result == "object")

# --- Case 6: chunkCb catches internally on the FIRST chunk, keeps streaming ---
c6State = {"caught": 0}
function OnFirstCatch(chunk) {
    extern c6State
    if c6State["caught"] == 0 {
        try {
            throw "first-chunk-boom"
        } catch e {
            c6State["caught"] = c6State["caught"] + 1
        }
    }
    return true
}

r6 = http.post(URL, json.stringify({"ct": "big"}), HDRS, chunkCb=OnFirstCatch, timeout=5)
check("chunkCb catches on first chunk: returns Response", r6 != void && type(r6).name == "object")
check("chunkCb catches on first chunk: full body delivered",
      StreamBodyCheck(r6, "eq", BIG_BODY) == "ok")
check("chunkCb catches on first chunk: stream kept going", c6State["caught"] == 1)

# --- Case 7: chunkCb catches internally on the SECOND chunk (first call clean) ---
c7State = {"calls": 0, "caught": 0}
function OnSecondCatch(chunk) {
    extern c7State
    c7State["calls"] = c7State["calls"] + 1
    if c7State["calls"] == 2 {
        try {
            d = {}
            d["missing"]
        } catch e {
            c7State["caught"] = c7State["caught"] + 1
        }
    }
    return true
}

r7 = http.post(URL, json.stringify({"ct": "big"}), HDRS, chunkCb=OnSecondCatch, timeout=5)
check("chunkCb catches on second chunk: returns Response", r7 != void && type(r7).name == "object")
check("chunkCb catches on second chunk: full body delivered",
      StreamBodyCheck(r7, "eq", BIG_BODY) == "ok")

# --- Case 8: chunkCb catches internally, then returns false -> abort path ---
c8State = {"calls": 0}
function OnCatchThenAbort(chunk) {
    extern c8State
    c8State["calls"] = c8State["calls"] + 1
    try {
        throw "abort-boom"
    } catch {
        # swallow, then request the abort via the return value below
    }
    return false
}

r8 = http.post(URL, json.stringify({"ct": "big"}), HDRS, chunkCb=OnCatchThenAbort, timeout=5)
check("chunkCb catch + abort returns partial Response", r8 != void && type(r8).name == "object")
check("chunkCb catch + abort: status is the real HTTP status", StatusOf(r8) == 200)
check("chunkCb catch + abort: body is the delivered prefix",
      StreamBodyCheck(r8, "prefix", BIG_BODY) == "ok")
check("chunkCb catch + abort: exactly one chunk delivered", c8State["calls"] == 1)

# --- Case 9: the catch body throws a NEW exception -> escapes the chunkCb ---
c9Threw = ""
try {
    http.post(URL, json.stringify({"ct": "json"}), HDRS, chunkCb=function(c) {
        try {
            throw "first"
        } catch e {
            throw "second:" + str(e)
        }
    }, timeout=1)
} catch e {
    c9Threw = str(e)
}
check("chunkCb catch-body rethrow escapes to the caller", c9Threw == "second:first")

<: %"\n{str(PASS)} passed, {str(FAIL)} failed\n"
if FAIL > 0 {
    <: "FAIL\n"
    exit(1)
}
<: "PASS\n"
