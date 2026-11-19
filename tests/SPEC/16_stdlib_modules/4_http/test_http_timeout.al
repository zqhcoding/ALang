#!al
# http client: keyword arguments + per-request timeout +
# void on failure. Depends on tests/SPEC/support/delay_server.al
# (127.0.0.1:19199, /delay/<seconds> path delays the response).
import http

# 1. named-arg timeout/connectTimeout above the server delay -> success
r = http.get("http://127.0.0.1:19199/delay/3", timeout=10, connectTimeout=5)
assert(r.body == "ok-sleep-3.0", "timeout=10 应成功, got [" + str(r.body) + "]")

# 2. named-arg timeout below the server delay -> TimeoutError(.timeoutSec)
try {
  http.get("http://127.0.0.1:19199/delay/3", timeout=1, connectTimeout=1)
  assert(false, "timeout=1 应抛 TimeoutError")
} catch e : TimeoutError {
  assert(e.timeoutSec != void, "TimeoutError 应携带 .timeoutSec")
}

# 3. default timeout=5s against an 8s-delayed endpoint -> TimeoutError
try {
  http.get("http://127.0.0.1:19199/delay/8")
  assert(false, "默认 5s 超时应抛 TimeoutError")
} catch e : TimeoutError {
  assert(true)
}

# 4. default timeout=5s against a 3s-delayed endpoint -> success
r = http.get("http://127.0.0.1:19199/delay/3")
assert(r.body == "ok-sleep-3.0", "默认 5s 内完成应成功, got [" + str(r.body) + "]")

# 5. POST named args: body/headers positional + timeout/connectTimeout keywords
r = http.post("http://127.0.0.1:19199/delay/3", "body", {"Content-Type": "text/plain"}, timeout=10, connectTimeout=5)
assert(r.body == "ok-sleep-3.0", "post kwargs got [" + str(r.body) + "]")

# 6. streaming POST: chunkCb keyword arg + timeout, chunk callback must fire
chunks = []
function OnChunk(c) {
  chunks.push(c)
  return true
}
r = http.post("http://127.0.0.1:19199/delay/3", "x", {}, chunkCb=OnChunk, timeout=10, connectTimeout=5)
assert(r.body == "ok-sleep-3.0", "stream kwargs got [" + str(r.body) + "]")
assert(chunks.len >= 1, "chunk 回调未触发")

# 7. all-positional (backward compatible): url, body, headers, chunkCb, timeout, connectTimeout
r = http.post("http://127.0.0.1:19199/delay/3", "x", {}, OnChunk, 10, 5)
assert(r.body == "ok-sleep-3.0", "positional stream got [" + str(r.body) + "]")
assert(chunks.len >= 2, "chunk 回调未触发（位置调用）")

<: "SPEC http timeout: PASS"