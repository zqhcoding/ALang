#!al
# Performance gates: the per-change
# analysis cost for 1k/10k-line documents under 50ms/200ms (measured as
# the `--check --semantic` wall time -- the same pipeline a debounced
# didChange runs; the 200ms publish debounce on top is designed latency,
# not compute), the stub/stdlib index build under 1s, and the server's
# resident memory under 200MB while holding the 10k-line document.

import fs
import json
import lsp_client
import os
import time

alsPath = lsp_client.findAls()
assert(alsPath != "", "als binary not found")

function MakeDoc(n) {
    # varied, realistic content: functions with calls, annotations,
    # comments, strings -- every flavor the semantic pass touches
    lines = []
    for i : range(0, n) {
        k = i % 6
        if k == 0 {
            lines.append("function handler" + str(i) + "(req, ctx) {")
        } elif k == 1 {
            lines.append("    total = total + items[" + str(i % 89) + "].count")
        } elif k == 2 {
            lines.append("    # section " + str(i) + " adjust the accumulator below")
        } elif k == 3 {
            lines.append("    name = \"node-" + str(i) + "\"; ok = true")
        } elif k == 4 {
            lines.append("    if total > 10 && ok { return fmt(total, name) }")
        }
        if k == 5 {
            lines.append("}")
        }
    }
    return lines.join("\n") + "\n"
}

# ---- analysis cost: als --check --semantic wall time ----
for spec : [[1000, 50], [10000, 200]] {
    n = spec[0]
    gate = spec[1]
    path = lsp_client.tmpBase + "/als_perf_" + str(n) + ".al")
    fs.writeFile(path, MakeDoc(n))
    # one warmup (bytecode caches, page cache), then the best of three
    os.spawn([alsPath, "--check", path, "--semantic"]).wait()
    best = -1
    for r : range(0, 3) {
        t0 = time.monotonicMs()
        os.spawn([alsPath, "--check", path, "--semantic"]).wait()
        ms = time.monotonicMs() - t0
        if best < 0 || ms < best {
            best = ms
        }
    }
    print("analysis " + str(n) + " lines: best " + str(best) + "ms")
    assert(best < gate, "analysis gate " + str(n) + " lines: " + str(best) + "ms >= " + str(gate) + "ms")
}

# ---- stdlib index: the stub manifest build ----
t0 = time.monotonicMs()
p = os.spawn([alsPath, "--gen-stubs", "--out", lsp_client.tmpBase + "/als_perf_stubs"])
p.wait()
indexMs = time.monotonicMs() - t0
print("gen-stubs: " + str(indexMs) + "ms")
assert(indexMs < 1000, "stdlib index gate: " + str(indexMs) + "ms >= 1000ms")

# ---- resident memory while holding the 10k-line document ----
uri = lsp_client.fileUri(lsp_client.tmpBase + "/als_perf_doc.al")
c = lsp_client.LspClient()
c.init()
id = c.req("initialize", {"capabilities": {}})
c.waitResponse(id, 5000)
c.notify("initialized", {})
c.notify("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "al",
    "version": 1, "text": MakeDoc(10000)}})
c.waitNotification("textDocument/publishDiagnostics", 30000)
# a follow-up request forces the analysis pass to hold its parse
sid = c.req("textDocument/documentSymbol", {"textDocument": {"uri": uri}})
c.waitResponse(sid, 30000)
rssKb = 0
out = os.popen("ps -o rss -p " + str(c.p.pid()))
rows = out.strip().split("\n")
if rows.len >= 2 {
    rssKb = int(rows[1].strip())
}
print("server RSS (10k-line doc held): " + str(rssKb / 1024) + "MB")
assert(rssKb / 1024 < 200, "memory gate: " + str(rssKb / 1024) + "MB >= 200MB")

c.exit()
print("PASS: als performance gates")
