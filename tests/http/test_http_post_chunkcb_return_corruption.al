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

# Multi-chunk SSE body: well above the client's 1024-byte recv buffer so the
# parser produces several on_body chunks (needed for the partial-abort check).
BIG_BODY = ""
i = 0
while i < 160 {
    BIG_BODY = BIG_BODY + "data: {\"n\":" + str(i) + "} payload payload payload\n\n"
    i = i + 1
}
BIG_RESP = {"body": BIG_BODY, "contentType": "text/event-stream"}

co http.serve("127.0.0.1", PORT, function(req) {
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

<: %"\n{str(PASS)} passed, {str(FAIL)} failed\n"
if FAIL > 0 {
    <: "FAIL\n"
    exit(1)
}
<: "PASS\n"
