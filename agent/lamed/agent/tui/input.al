import ansi

_history = []
_historyPos = 0
_draftInput = ""
_promptWidth = 0

function _ReadKey() {
    b = readRaw(1)
    if b == void { return void }
    if b == "\n" || b == chr(13) { return "\n" }
    if b == chr(127) || b == chr(8) { return chr(127) }
    if b == chr(4) { return void }
    if b == chr(1) { return chr(1) }
    if b == chr(5) { return chr(5) }
    if b == chr(3) { return chr(3) }
    if b == chr(9) { return chr(9) }
    if b == chr(12) { return chr(12) }
    if b == chr(27) {
        seq = b
        while true {
            bn = readRaw(1)
            if bn == void { return seq }
            if bn >= "A" && bn <= "Z" { return seq + bn }
            if bn >= "a" && bn <= "z" { return seq + bn }
            if bn == "~" { return seq + bn }
            seq = seq + bn
        }
    }
    return b
}

function _StrDisplayWidth(s) {
    return s.len
}

function _Redraw(buf, pos, maxWidth) {
    <: "\r"
    if _promptWidth > 0 {
        <: chr(27) + "[" + _promptWidth + "C"
    }
    if maxWidth != void && maxWidth > 0 {
        <: chr(27) + "[" + (maxWidth - 1) + "X"
    } else {
        <: chr(27) + "[K"
    }
    <: buf
    if buf.len > pos {
        <: chr(27) + "[" + (buf.len - pos) + "D"
    }
}

function ReadLine(maxWidth, promptWidth) {
    if promptWidth == void { promptWidth = 0 }
    extern _promptWidth
    _promptWidth = promptWidth
    buf = ""
    pos = 0
    setRawMode(true)
    while true {
        key = _ReadKey()
        if key == void { break }
        if key == "\n" {
            <: "\r\n"
            if buf != "" {
                if _history.len == 0 || _history[_history.len - 1] != buf {
                    _history.append(buf)
                }
            }
            _historyPos = _history.len
            _draftInput = ""
            setRawMode(false)
            return buf
        }
        if key == chr(127) {
            if pos > 0 {
                buf = buf.slice(0, pos - 1) + buf.slice(pos)
                pos = pos - 1
                _Redraw(buf, pos, maxWidth)
            }
            continue
        }
        if key == chr(1) {
            if pos > 0 {
                <: chr(27) + "[" + pos + "D"
                pos = 0
            }
            continue
        }
        if key == chr(5) {
            if pos < buf.len {
                remain = buf.len - pos
                if remain > 0 { <: chr(27) + "[" + remain + "C" }
                pos = buf.len
            }
            continue
        }
        if key == chr(27) + "[A" {
            if _history.len > 0 && _historyPos > 0 {
                if _historyPos >= _history.len {
                    _draftInput = buf
                }
                _historyPos = _historyPos - 1
                buf = _history[_historyPos]
                pos = buf.len
                _Redraw(buf, pos, maxWidth)
            }
            continue
        }
        if key == chr(27) + "[B" {
            if _historyPos < _history.len {
                _historyPos = _historyPos + 1
                if _historyPos >= _history.len {
                    buf = _draftInput
                } else {
                    buf = _history[_historyPos]
                }
                pos = buf.len
                _Redraw(buf, pos, maxWidth)
            }
            continue
        }
        if key == chr(27) + "[C" {
            if pos < buf.len {
                <: chr(27) + "[1C"
                pos = pos + 1
            }
            continue
        }
        if key == chr(27) + "[D" {
            if pos > 0 {
                <: chr(27) + "[1D"
                pos = pos - 1
            }
            continue
        }
        if key == chr(27) + "[H" {
            if pos > 0 {
                <: chr(27) + "[" + pos + "D"
                pos = 0
            }
            continue
        }
        if key == chr(27) + "[F" {
            if pos < buf.len {
                remain = buf.len - pos
                if remain > 0 { <: chr(27) + "[" + remain + "C" }
                pos = buf.len
            }
            continue
        }
        if key == chr(27) + "[3~" {
            if pos < buf.len {
                buf = buf.slice(0, pos) + buf.slice(pos + 1)
                _Redraw(buf, pos, maxWidth)
            }
            continue
        }
        if maxWidth != void && maxWidth > 0 {
            if _promptWidth + _StrDisplayWidth(buf) >= maxWidth - 1 {
                continue
            }
        }
        buf = buf.slice(0, pos) + key + buf.slice(pos)
        pos = pos + 1
        _Redraw(buf, pos, maxWidth)
    }
    setRawMode(false)
    return void
}
