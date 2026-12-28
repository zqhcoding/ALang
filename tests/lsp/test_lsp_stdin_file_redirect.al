#!al
# Guard: als driven through a redirected FILE stdin answers initialize and
# exits at EOF. On Windows the wait loop polled PeekNamedPipe on the
# non-pipe handle, which always fails there, so the server never read a byte
# and hung with zero output under `< file` (record 267). The pipe-pair shape
# is covered by the other lsp guards through lsp_client; this one pins the
# redirect shape on every platform.
import fs
import os
import path
import sys
import time

isWin = os.uname().get("sysname", "").contains("Win")
binName = isWin ? "als.exe" : "als"
alsPath = ""
for cand : ["output/bin/" + binName, "../output/bin/" + binName, "../../output/bin/" + binName] {
    if fs.exists(cand) {
        alsPath = isWin ? cand.replace("/", "\\") : cand
        break
    }
}
assert(alsPath != "", "als binary not found relative to the working directory")

initReq = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"processId\":null,\"rootUri\":null,\"capabilities\":{}}}"
frame = "Content-Length: " + str(initReq.byteLen) + "\r\n\r\n" + initReq

tmpBase = path.toSlash(path.dirName(fs.realpath(sys.argv[0]))) + "/.lsp-fixtures"
fs.mkDir(tmpBase, existOk=true)
initFile = tmpBase + "/stdin_redirect_init.txt"
fs.writeFile(initFile, frame)

# `als < file` needs a shell on both platforms; stderr goes to a file so a
# protocol error surfaces in the assertion context.
errFile = tmpBase + "/stdin_redirect_stderr.txt"
p = void
if isWin {
    cmdLine = alsPath + " < " + initFile + " 2> " + errFile
    p = os.spawn(["cmd", "/c", cmdLine])
} else {
    cmdLine = "'" + alsPath + "' < '" + initFile + "' 2> '" + errFile + "'"
    p = os.spawn(["sh", "-c", cmdLine])
}

out = ""
deadline = time.timeMs() + 10000
exited = false
while time.timeMs() < deadline {
    c = p.read()
    if c.len > 0 {
        out = out + c
    }
    if p.exited() {
        exited = true
        out = out + p.read()
        break
    }
    time.sleep(0.05)
}
assert(exited, "als must exit at EOF on a redirected file within the budget")
assert(out.contains("Content-Length:"), "als must answer initialize on redirected stdin, got: " + out)
assert(out.contains("\"id\":1"), "the initialize response must carry the request id, got: " + out)

err = fs.exists(errFile) ? fs.readFile(errFile) : ""
assert(err.strip() == "", "als must not report a protocol error, stderr: " + err)

fs.removeFile(initFile)
fs.removeFile(errFile)
<: "test_lsp_stdin_file_redirect: PASS\n"
