#!al
# Workspace watcher consistency: changes made to
# workspace .al files OUTSIDE the server (created, modified, deleted by
# the test process) reach the index through the platform watcher thread;
# the server rebuilds the index debounced and workspace/symbol reflects
# the new state. No didOpen/didChange is involved for the watched files.

import fs
import json
import lsp_client
import os
import time

alsPath = lsp_client.findAls()
assert(alsPath != "", "als binary not found")

WS = lsp_client.tmpBase + "/als_watch_ws_" + str(os.pid())
try {
    fs.removeTree(WS)
} catch e {
}
fs.mkDir(WS, true, false)
fs.writeFile(WS + "/base.al", "function baseFinder() {\n    return 1\n}\n")

c = lsp_client.LspClient()
c.init()
id = c.req("initialize", {"capabilities": {}, "rootUri": lsp_client.fileUri(WS)})
c.waitResponse(id, 5000)
c.notify("initialized", {})

function SymbolHit(query) {
    sid = c.req("workspace/symbol", {"query": query})
    r = c.waitResponse(sid, 5000)
    return r.get("result")
}

# baseline: the index knows the initial file
hits = SymbolHit("baseFinder")
assert(hits.len == 1, "baseline symbol indexed, got " + str(hits.len))

# 1. a file created outside the server reaches the index
fs.writeFile(WS + "/added.al", "function freshFinder() {\n    return 2\n}\n")
deadline = time.monotonicMs() + 10000
found = false
while time.monotonicMs() < deadline {
    if SymbolHit("freshFinder").len == 1 {
        found = true
        break
    }
    time.sleep(0.2)
}
assert(found, "created file indexed by the watcher")

# 2. a modification outside the server reaches the index
fs.writeFile(WS + "/base.al", "function baseFinder() {\n    return 1\n}\n" +
    "function lateFinder() {\n    return 3\n}\n")
deadline = time.monotonicMs() + 10000
found = false
while time.monotonicMs() < deadline {
    if SymbolHit("lateFinder").len == 1 {
        found = true
        break
    }
    time.sleep(0.2)
}
assert(found, "modified file reindexed by the watcher")

# 3. a deletion outside the server drops the index entry
fs.removeFile(WS + "/added.al")
deadline = time.monotonicMs() + 10000
gone = false
while time.monotonicMs() < deadline {
    if SymbolHit("freshFinder").len == 0 {
        gone = true
        break
    }
    time.sleep(0.2)
}
assert(gone, "deleted file dropped from the index")

# non-.al changes never wake the rebuild
fs.writeFile(WS + "/notes.txt", "ignore me\n")
time.sleep(1.0)
hits = SymbolHit("baseFinder")
assert(hits.len == 1, "non-source changes keep the index intact")

c.exit()

try {
    fs.removeTree(WS)
} catch e {
}

print("PASS: lsp workspace watcher")
