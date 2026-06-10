import style
import time
import os

_ESC = chr(27)
_LETTER = _ESC + "[1;94m"
_BG = style.ANSI_GRAY
_RESET = style.ANSI_RESET
_CURSOR_UP = _ESC + "[3A"
_CR = "\r"

_SYMBOLS = ["○", "●", "◉", "◎"]
_PATTERN = [
    [1, 1, 1, 2, 2, 2, 3, 3, 3, 0, 0, 0, 0],
    [1, 1, 1, 2, 2, 2, 3, 3, 3, 0, 0, 0, 0],
    [1, 1, 1, 2, 2, 2, 3, 3, 3, 0, 0, 0, 0]
]

_TEXT = [
    "Λ-Lang ReAct Agent",
    "Qwen3 8B · Ollama",
    "~/repo/alang"
]

_TEXT_COLOR = [
    _ESC + "[36m",
    _ESC + "[32m",
    _ESC + "[34m"
]

_PATTERN_W = 13
_FRAME_DELAY = 0.3

function IsLetter(row, col, offset) {
    if col >= offset && col < offset + 5 {
        w = col - offset
        if row == 0 && w == 2 { return true }
        if row == 1 && (w == 1 || w == 3) { return true }
        if row == 2 && (w == 0 || w == 4) { return true }
    }
    return false
}

function BuildFrame(offset) {
    result = ""
    r = 0
    while r < 3 {
        rowIdx = _PATTERN[r]
        c = 0
        while c < _PATTERN_W {
            ch = _SYMBOLS[rowIdx[c]]
            if IsLetter(r, c, offset) {
                result = result + _LETTER + "●" + _RESET
            } else {
                result = result + _BG + ch + _RESET
            }
            c = c + 1
        }
        result = result + "    " + _TEXT_COLOR[r] + _TEXT[r] + _RESET + "\n"
        r = r + 1
    }
    return result
}

function ShowBanner() {
    cwd = os.getCwd()
    home = os.getEnv("HOME")
    if home != void && cwd.startsWith(home) {
        cwd = "~" + cwd.slice(home.len, cwd.len)
    }
    _TEXT[2] = cwd

    frames = []
    cycle = 0
    while cycle < 2 {
        s = 0
        while s < 9 {
            frames.append(BuildFrame(s))
            s = s + 1
        }
        s = 7
        while s >= 0 {
            frames.append(BuildFrame(s))
            s = s - 1
        }
        cycle = cycle + 1
    }
    frames.append(BuildFrame(4))
    <: frames[0]
    time.sleep(_FRAME_DELAY)
    s = 1
    while s < frames.len {
        <: _CURSOR_UP + _CR + frames[s]
        time.sleep(_FRAME_DELAY)
        s = s + 1
    }
}
