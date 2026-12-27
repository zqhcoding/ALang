#!al
# Raw-mode line editor for the REPL: readline-style input with history
# navigation, in-place cursor editing, UTF-8 (rune-granular) input handling,
# and Tab-completion support, built on setRawMode(true) + readRaw(1). The
# terminal stays in raw mode for the whole session, so ISIG is off and
# Ctrl-C arrives as the 0x03 byte (abort line) while Ctrl-D on an empty line
# is EOF. The caller enables raw mode before the first ReadLine and disables
# it after the loop ends. Non-tty stdin never reaches this module - the REPL
# core keeps its readLine fallback there.

import os
import math

ESC = "\x1b"

# Wrap a count of cells into the number of screen rows it occupies.
function RowsFor(width, cols) {
    rows = math.div(width, cols)
    if width % cols > 0 {
        rows += 1
    }
    if rows < 1 {
        rows = 1
    }
    return rows
}

class LineEditor {
    prompt = ""
    chars = []          # one string element per rune, so edits land on character boundaries
    cur = 0             # cursor position as an index into chars
    cols = 80
    blockRows = 1       # screen rows the prompt+buffer block currently spans
    curRow = 0          # screen row the terminal cursor sits on, 0-based within the block
    history = []        # shared accepted-lines list, oldest first (reference semantics)
    histIdx = 0         # == history.len means the draft buffer, anything below walks history
    draft = ""          # buffer being composed, kept while walking history

    function Init(prompt, history, cols) {
        this.prompt = prompt
        this.history = history
        this.cols = cols
        return this
    }

    function Write(s) {
        <: s
    }

    function Reset() {
        this.chars = []
        this.cur = 0
        this.blockRows = 1
        this.curRow = 0
        this.histIdx = this.history.len
        this.draft = ""
    }

    function SetBuf(text) {
        arr = []
        for ch : text {
            arr.append(ch)
        }
        this.chars = arr
        this.cur = arr.len
    }

    function JoinBuf() {
        out = ""
        for ch : this.chars {
            out = out + ch
        }
        return out
    }

    # Redraw the input block: move from the current cursor row to the block
    # top, erase every row the block (and its previous size) spans, rewrite
    # prompt+buffer, and park the cursor at the edit position.
    function Render() {
        prevRows = this.blockRows
        total = this.prompt.len + this.chars.len
        rows = RowsFor(total, this.cols)
        pos = this.prompt.len + this.cur
        row = math.div(pos, this.cols)
        if row > rows - 1 {
            row = rows - 1
        }
        col = pos % this.cols
        eraseRows = prevRows > rows ? prevRows : rows
        out = ""
        if this.curRow > 0 {
            out = out + ESC + "[" + str(this.curRow) + "A"
        }
        out = out + "\r"
        i = 0
        while i < eraseRows {
            out = out + "\x1b[2K"
            if i < eraseRows - 1 {
                out = out + "\x1b[1B"
            }
            i += 1
        }
        if eraseRows > 1 {
            out = out + ESC + "[" + str(eraseRows - 1) + "A"
        }
        out = out + "\r" + this.prompt
        for ch : this.chars {
            out = out + ch
        }
        if row < rows - 1 {
            out = out + ESC + "[" + str(rows - 1 - row) + "A"
        }
        out = out + "\r"
        if col > 0 {
            out = out + ESC + "[" + str(col) + "C"
        }
        this.blockRows = rows
        this.curRow = row
        this.Write(out)
    }

    # Read one line. Returns a dict: {"kind": "line", "line": str} on Enter,
    # {"kind": "eof"} on Ctrl-D over an empty buffer or a closed stdin, and
    # {"kind": "interrupt"} on Ctrl-C. Tab is reported as kind "tab" so the
    # REPL core can drive completion and then hand control back.
    function ReadLine() {
        this.chars = []
        this.cur = 0
        this.histIdx = this.history.len
        this.draft = ""
        this.Write(this.prompt)
        plen = this.prompt.len
        this.blockRows = RowsFor(plen, this.cols)
        this.curRow = plen > 0 ? math.div(plen - 1, this.cols) : 0
        while true {
            b = readRaw(1)
            if b == void {
                this.Write("\r\n")
                return {"kind": "eof", "line": ""}
            }
            byte = b.byte(0)
            if byte == 0x0d || byte == 0x0a {
                line = this.JoinBuf()
                this.Write("\r\n")
                return {"kind": "line", "line": line}
            }
            if byte == 0x03 {
                this.Write("^C\r\n")
                return {"kind": "interrupt", "line": ""}
            }
            if byte == 0x04 {
                if this.chars.len == 0 {
                    this.Write("\r\n")
                    return {"kind": "eof", "line": ""}
                }
                this.DeleteForward()
                this.Render()
                continue
            }
            if byte == 0x08 || byte == 0x7f {
                this.Backspace()
                this.Render()
                continue
            }
            if byte == 0x1b {
                this.HandleEscape()
                continue
            }
            if byte == 0x01 {
                this.MoveHome()
                this.Render()
                continue
            }
            if byte == 0x05 {
                this.MoveEnd()
                this.Render()
                continue
            }
            if byte == 0x02 {
                this.StepLeft()
                this.Render()
                continue
            }
            if byte == 0x06 {
                this.StepRight()
                this.Render()
                continue
            }
            if byte == 0x0b {
                this.KillToEnd()
                this.Render()
                continue
            }
            if byte == 0x15 {
                this.KillToStart()
                this.Render()
                continue
            }
            if byte == 0x17 {
                this.KillWord()
                this.Render()
                continue
            }
            if byte == 0x0c {
                # Clear the screen and start the input block from the top.
                this.Write("\x1b[2J\x1b[3J\x1b[H")
                this.blockRows = 1
                this.curRow = 0
                this.Render()
                continue
            }
            if byte == 0x10 {
                this.HistoryPrev()
                this.Render()
                continue
            }
            if byte == 0x0e {
                this.HistoryNext()
                this.Render()
                continue
            }
            if byte == 0x09 {
                return {"kind": "tab", "line": this.JoinBuf()}
            }
            if byte < 0x20 || byte == 0x7f {
                continue
            }
            if byte < 0x80 {
                this.InsertChar(chr(byte))
                this.Render()
                continue
            }
            cp = this.DecodeUtf8(byte)
            if cp >= 0 {
                this.InsertChar(chr(cp))
                this.Render()
            }
        }
    }

    function InsertChar(ch) {
        this.chars = this.chars.slice(0, this.cur) + [ch] + this.chars.slice(this.cur)
        this.cur += 1
    }

    function Backspace() {
        if this.cur > 0 {
            this.chars = this.chars.slice(0, this.cur - 1) + this.chars.slice(this.cur)
            this.cur -= 1
        }
    }

    function DeleteForward() {
        if this.cur < this.chars.len {
            this.chars = this.chars.slice(0, this.cur) + this.chars.slice(this.cur + 1)
        }
    }

    function StepLeft() {
        if this.cur > 0 {
            this.cur -= 1
        }
    }

    function StepRight() {
        if this.cur < this.chars.len {
            this.cur += 1
        }
    }

    function MoveHome() {
        this.cur = 0
    }

    function MoveEnd() {
        this.cur = this.chars.len
    }

    function KillToEnd() {
        this.chars = this.chars.slice(0, this.cur)
    }

    function KillToStart() {
        this.chars = this.chars.slice(this.cur)
        this.cur = 0
    }

    function KillWord() {
        i = this.cur
        while i > 0 && this.chars[i - 1] == " " {
            i -= 1
        }
        while i > 0 && this.chars[i - 1] != " " {
            i -= 1
        }
        this.chars = this.chars.slice(0, i) + this.chars.slice(this.cur)
        this.cur = i
    }

    # Decode a multi-byte UTF-8 sequence after its lead byte. Continuation
    # bytes arrive through the same blocking single-byte reads; a malformed
    # or truncated sequence is dropped whole rather than inserted as garbage.
    function DecodeUtf8(lead) {
        need = 0
        cp = 0
        if lead >= 0xC2 && lead <= 0xDF {
            need = 1
            cp = lead - 0xC0
        } else if lead >= 0xE0 && lead <= 0xEF {
            need = 2
            cp = lead - 0xE0
        } else if lead >= 0xF0 && lead <= 0xF4 {
            need = 3
            cp = lead - 0xF0
        } else {
            return -1
        }
        i = 0
        while i < need {
            b2 = readRaw(1)
            if b2 == void {
                return -1
            }
            v = b2.byte(0)
            if v < 0x80 || v > 0xBF {
                return -1
            }
            cp = cp * 64 + (v - 0x80)
            i += 1
        }
        return cp
    }

    # After ESC: '[' starts a CSI sequence (read until the 0x40-0x7e final
    # byte, collecting digit/semicolon parameters), 'O' starts an SS3
    # sequence (application-mode arrows and F-keys). A bare ESC or an Alt
    # chord waits for the next byte and ignores it - terminals emit the full
    # arrow sequence in one write, so the only visible cost is that pressing
    # Escape alone consumes one following keystroke.
    function HandleEscape() {
        b2 = readRaw(1)
        if b2 == void {
            return
        }
        c2 = b2.byte(0)
        if c2 == 0x5b {
            params = ""
            while true {
                b3 = readRaw(1)
                if b3 == void {
                    return
                }
                c3 = b3.byte(0)
                if c3 >= 0x40 && c3 <= 0x7e {
                    this.DispatchCsi(params, c3)
                    return
                }
                params = params + chr(c3)
            }
        }
        if c2 == 0x4f {
            b3 = readRaw(1)
            if b3 == void {
                return
            }
            c3 = b3.byte(0)
            if c3 == 0x41 {
                this.HistoryPrev()
                this.Render()
            } else if c3 == 0x42 {
                this.HistoryNext()
                this.Render()
            } else if c3 == 0x43 {
                this.StepRight()
                this.Render()
            } else if c3 == 0x44 {
                this.StepLeft()
                this.Render()
            } else if c3 == 0x48 {
                this.MoveHome()
                this.Render()
            } else if c3 == 0x46 {
                this.MoveEnd()
                this.Render()
            }
        }
    }

    function DispatchCsi(params, final) {
        if final == 0x41 {
            this.HistoryPrev()
        } else if final == 0x42 {
            this.HistoryNext()
        } else if final == 0x43 {
            this.StepRight()
        } else if final == 0x44 {
            this.StepLeft()
        } else if final == 0x48 {
            this.MoveHome()
        } else if final == 0x46 {
            this.MoveEnd()
        } else if final == 0x7e {
            code = this.FirstParam(params)
            if code == 3 {
                this.DeleteForward()
            } else if code == 1 || code == 7 {
                this.MoveHome()
            } else if code == 4 || code == 8 {
                this.MoveEnd()
            }
        }
        this.Render()
    }

    # First numeric parameter of a CSI sequence, 0 when absent or malformed.
    function FirstParam(params) {
        num = ""
        for c : params {
            if c >= "0" && c <= "9" {
                num = num + c
            } else {
                break
            }
        }
        if num.len == 0 {
            return 0
        }
        return int(num)
    }

    # History walk, one entry per keypress. The buffer text at the moment of
    # the first recall becomes the search draft: an empty draft walks the
    # history linearly, a non-empty draft filters entries by prefix (modern
    # Python behavior). Down past the newest entry restores the draft.
    function HistoryPrev() {
        if this.history.len == 0 {
            return
        }
        if this.histIdx == this.history.len {
            this.draft = this.JoinBuf()
        }
        idx = this.histIdx - 1
        while idx >= 0 {
            if this.draft.len == 0 || this.history[idx].startsWith(this.draft) {
                this.histIdx = idx
                this.SetBuf(this.history[idx])
                return
            }
            idx -= 1
        }
    }

    function HistoryNext() {
        if this.histIdx >= this.history.len {
            return
        }
        idx = this.histIdx + 1
        while idx < this.history.len {
            if this.draft.len == 0 || this.history[idx].startsWith(this.draft) {
                this.histIdx = idx
                this.SetBuf(this.history[idx])
                return
            }
            idx += 1
        }
        this.histIdx = this.history.len
        this.SetBuf(this.draft)
    }

    # --- Tab completion support -------------------------------------------

    # The completion word touching the cursor, as {word, start}.
    function WordAtCursor() {
        start = this.cur
        while start > 0 {
            c = this.chars[start - 1]
            if (c >= "a" && c <= "z") || (c >= "A" && c <= "Z") || c == "_" || (c >= "0" && c <= "9") || (c == "/" && start - 1 == 0) {
                start -= 1
            } else {
                break
            }
        }
        word = ""
        i = start
        while i < this.cur {
            word = word + this.chars[i]
            i += 1
        }
        return {"word": word, "start": start}
    }

    # Replace the completion word with the inserted text.
    function ReplaceWord(start, text) {
        this.chars = this.chars.slice(0, start) + CharsOf(text) + this.chars.slice(this.cur)
        this.cur = start + text.len
    }

    # The candidate list printed under the prompt pushes the input block
    # down: after the listing the cursor sits on a fresh line, so the block
    # state resets and the next Render rebuilds from there.
    function NoteCandidates(lines) {
        this.Write("\r\n")
        for line : lines {
            this.Write(line + "\r\n")
        }
        this.blockRows = 1
        this.curRow = 0
        this.Render()
    }
}

function CharsOf(text) {
    arr = []
    for ch : text {
        arr.append(ch)
    }
    return arr
}
