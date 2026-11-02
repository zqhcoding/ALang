#!al
# SPEC 16.1 mode legend: validate the mode-legend claims.
#
# - 双模式 (dual-mode): main coroutine cooperatively blocks until completion;
#   in co the call yields and a sibling coroutine keeps progressing.
# - 同步 (sync): returns immediately in any context.
import fs
import os
import time

# --- 双模式 in main coroutine: blocking call completes with its result ---
tmpFile = "/tmp/al_spec_mode_legend_" + str(os.pid()) + ".txt"
fs.writeFile(tmpFile, "legend-ok")

# Direct call in main: blocks until done, returns the content
content = fs.readFile(tmpFile)
assert(content == "legend-ok", "main blocking fs.readFile should return content, got: " + str(content))

# --- 双模式 in co: the call yields; a sibling coroutine progresses meanwhile ---
counter = 0
function Bump() {
    extern counter
    for i : range(50) {
        counter = counter + 1
        time.sleep(0.001)
    }
    return counter
}

function ReadInCo() {
    return fs.readFile(tmpFile)
}

cb = co Bump()
cr = co ReadInCo()
r = cr.result
assert(r == "legend-ok", "co fs.readFile should complete with content")
# While the reader coroutine was parked on file I/O, the sibling co must have
# been scheduled (progress > 0) -- that is the 双模式 yield claim.
assert(counter > 0, "sibling co should progress while the reader yields, got " + str(counter))
assert(cb.result == 50, "sibling co should complete after the reader finishes")

# --- 同步 in main: returns immediately (bool, no blocking machinery) ---
assert(fs.exists(tmpFile) == true)
assert(fs.exists("/nonexistent_spec_legend_xyz") == false)

fs.removeFile(tmpFile)

<: "PASS: §16.1 mode legend (dual-mode main/co, sync)"
