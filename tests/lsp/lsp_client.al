# Shared LSP test client.
#
# A tiny JSON-RPC-over-stdio driver used by the tests/lsp/*.al consistency
# tests: it spawns the real `als` binary, frames requests, and reads framed
# responses/notifications. Not a test itself (no test_ prefix).
#
# Frame format: "Content-Length: N\r\n\r\n" + N bytes of JSON.

import fs
import json
import os
import sys
import time

# Scratch root for lsp fixtures and workspaces, and its file-URI form.
# Windows needs the drive form "file:///C:/..." while POSIX uses
# "file:///tmp/..."; both fall out of fileUri() with forward-slash paths.
tmpBase = "/tmp"
if sys.platform == "windows" {
    tmpBase = os.getEnv("TEMP", ".").replace("\\", "/")
}

function fileUri(p) {
    if sys.platform == "windows" {
        return "file:///" + p.replace("\\", "/")
    }
    return "file://" + p
}

# Locate the als binary relative to the working directory (the suite may
# run from the repo root, tests/, or tests/lsp/). The exe suffix is part of
# the name on Windows.
function findAls() {
    isWin = os.uname().get("sysname", "").contains("Win")
    binName = isWin ? "als.exe" : "als"
    paths = ["output/bin/" + binName, "../output/bin/" + binName, "../../output/bin/" + binName]
    for cand : paths {
        if fs.exists(cand) {
            if isWin {
                return cand.replace("/", "\\")
            }
            return cand
        }
    }
    return ""
}

# Client state: p = spawned process, nextId = request id counter, buf =
# the unread framed-input accumulator. ALang constructors initialize
# attributes only, so setup runs in an explicit init() the caller invokes.
class LspClient {
    p = void
    nextId = 0
    buf = ""

    function init() {
        alsPath = findAls()
        if alsPath == "" {
            assert(false, "als binary not found relative to the working directory")
        }
        this.p = os.spawn([alsPath])
        this.nextId = 1
        this.buf = ""
    }

    function req(methodName, params) {
        id = this.nextId
        this.nextId += 1
        body = json.dumps({"jsonrpc": "2.0", "id": id, "method": methodName, "params": params})
        # Content-Length counts octets, not codepoints (.len is
        # codepoint-aware) - a CJK payload framed with .len truncates the
        # body and corrupts the next frame.
        this.p.write("Content-Length: " + str(body.byteLen) + "\r\n\r\n" + body)
        return id
    }

    function notify(methodName, params) {
        body = json.dumps({"jsonrpc": "2.0", "method": methodName, "params": params})
        this.p.write("Content-Length: " + str(body.byteLen) + "\r\n\r\n" + body)
    }

    # Wait for one complete framed JSON message. Returns the parsed value,
    # or void on timeout.
    function readMessage(timeoutMs) {
        deadline = time.monotonicMs() + timeoutMs
        while time.monotonicMs() < deadline {
            msg = tryParseFrame()
            if msg != void && msg != "" {
                return json.loads(msg)
            }
            chunk = this.p.read()
            if chunk != "" {
                this.buf += chunk
            }
            time.sleep(0.005)
        }
        return void
    }

    # Wait for a RESPONSE with the given id (skipping notifications like
    # publishDiagnostics). Returns the parsed response object.
    function waitResponse(id, timeoutMs) {
        deadline = time.monotonicMs() + timeoutMs
        while time.monotonicMs() < deadline {
            msg = readMessage(100)
            if msg == void {
                continue
            }
            if msg.get("id") == id {
                return msg
            }
        }
        assert(false, "no response for request id " + str(id) + " within budget")
        return {}
    }

    # Wait for a NOTIFICATION with the given method (skipping responses).
    function waitNotification(methodName, timeoutMs) {
        deadline = time.monotonicMs() + timeoutMs
        while time.monotonicMs() < deadline {
            msg = readMessage(100)
            if msg == void {
                continue
            }
            if msg.get("method") == methodName {
                return msg
            }
        }
        assert(false, "no notification " + methodName + " within budget")
        return {}
    }

    function tryParseFrame() {
        hdrEnd = this.buf.find("\r\n\r\n")
        if hdrEnd == -1 {
            return ""
        }
        header = this.buf.slice(0, hdrEnd)
        lenLine = "Content-Length: "
        len = -1
        # Header may carry several lines; find the Content-Length one.
        pos = header.find(lenLine)
        if pos != -1 {
            valStart = pos + lenLine.len
            valEnd = header.find("\r\n", pos)
            if valEnd == -1 {
                valEnd = header.len
            }
            len = int(header.slice(valStart, valEnd).strip())
        }
        if len == -1 {
            # Unrecoverable garbage: drop it so the next frame can parse.
            this.buf = this.buf.slice(hdrEnd + 4)
            return ""
        }
        total = hdrEnd + 4 + len
        if this.buf.len < total {
            return ""
        }
        body = this.buf.slice(hdrEnd + 4, total)
        this.buf = this.buf.slice(total)
        return body
    }

    function exit() {
        this.notify("exit", {})
        code = this.p.wait()
        return code
    }
}
