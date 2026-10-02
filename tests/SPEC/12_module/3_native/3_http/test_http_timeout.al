#!al
# SPEC section 12.3.3 http client: keyword arguments + per-request timeout +
# void on failure. Depends on tests/SPEC/support/delay_server.al
# (127.0.0.1:19199, /delay/<seconds> path delays the response).
import http

# 1. 具名参数 timeout/connectTimeout：显式值大于服务端延迟 -> 成功
r = http.get("http://127.0.0.1:19199/delay/3", timeout=10, connectTimeout=5)
assert(r.body == "ok-sleep-3.0", "timeout=10 应成功, got [" + str(r.body) + "]")

# 2. 具名参数 timeout 小于服务端延迟 -> TimeoutError(.timeoutSec)
try {
  http.get("http://127.0.0.1:19199/delay/3", timeout=1, connectTimeout=1)
  assert(false, "timeout=1 应抛 TimeoutError")
} catch e : TimeoutError {
  assert(e.timeoutSec != void, "TimeoutError 应携带 .timeoutSec")
}

# 3. 默认 timeout=5s：延迟 8s 端点 -> TimeoutError
try {
  http.get("http://127.0.0.1:19199/delay/8")
  assert(false, "默认 5s 超时应抛 TimeoutError")
} catch e : TimeoutError {
  assert(true)
}

# 4. 默认 timeout=5s：延迟 3s 端点 -> 成功
r = http.get("http://127.0.0.1:19199/delay/3")
assert(r.body == "ok-sleep-3.0", "默认 5s 内完成应成功, got [" + str(r.body) + "]")

# 5. POST 具名参数：body/headers 位置 + timeout/connectTimeout 关键字
r = http.post("http://127.0.0.1:19199/delay/3", "body", {"Content-Type": "text/plain"}, timeout=10, connectTimeout=5)
assert(r.body == "ok-sleep-3.0", "post kwargs got [" + str(r.body) + "]")

# 6. 流式 POST：chunkCb 关键字参数 + timeout，块回调应触发
chunks = []
function OnChunk(c) {
  chunks.push(c)
  return true
}
r = http.post("http://127.0.0.1:19199/delay/3", "x", {}, chunkCb=OnChunk, timeout=10, connectTimeout=5)
assert(r.body == "ok-sleep-3.0", "stream kwargs got [" + str(r.body) + "]")
assert(chunks.len >= 1, "chunk 回调未触发")

# 7. 全位置参数（向后兼容）：url, body, headers, chunkCb, timeout, connectTimeout
r = http.post("http://127.0.0.1:19199/delay/3", "x", {}, OnChunk, 10, 5)
assert(r.body == "ok-sleep-3.0", "positional stream got [" + str(r.body) + "]")
assert(chunks.len >= 2, "chunk 回调未触发（位置调用）")

<: "SPEC http timeout: PASS"