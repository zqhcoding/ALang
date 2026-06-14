import ansi
import input
import os

_state = {"width": 0, "height": 0, "boxHeight": 3, "onResizeCb": void}

function Init() {
    ts = os.getTermSize()
    _state["width"] = ts["cols"]
    _state["height"] = ts["rows"]
}

function GetWidth() { return _state["width"] }

function GetHeight() { return _state["height"] }

function GetBoxHeight() { return _state["boxHeight"] }

function ContentHeight() { return _state["height"] - _state["boxHeight"] }

function OnResize(cb) { _state["onResizeCb"] = cb }

function UpdateSize() {
    try {
        ts = os.getTermSize()
        _state["width"] = ts["cols"]
        _state["height"] = ts["rows"]
    } catch e {}
}

function HandleResize() {
    UpdateSize()
    cb = _state["onResizeCb"]
    if cb != void { cb() }
}

function DrawInputBox() {
    w = _state["width"]
    h = _state["height"]
    inner = w - 2
    C = ansi.RGB(136, 136, 136)

    <: ansi.CURSOR_SAVE

    <: ansi.CURSOR_POS(h - 2, 1)
    line1 = C + ansi.B_TL
    i = 0
    while i < inner {
        line1 = line1 + ansi.B_H
        i = i + 1
    }
    <: line1 + ansi.B_TR + ansi.RESET + ansi.CLEAR_EOL

    <: ansi.CURSOR_POS(h - 1, 1)
    <: C + ansi.B_V + ansi.RESET + " "
    <: ansi.BOLD + ansi.RGB(255, 255, 255) + "> " + ansi.RESET
    <: ansi.DIM + ansi.RGB(102, 102, 102) + "Ask anything..." + ansi.RESET
    j = 18
    while j < inner {
        <: " "
        j = j + 1
    }
    <: C + ansi.B_V + ansi.RESET + ansi.CLEAR_EOL

    <: ansi.CURSOR_POS(h, 1)
    line3 = C + ansi.B_BL
    k = 0
    while k < inner {
        line3 = line3 + ansi.B_H
        k = k + 1
    }
    <: line3 + ansi.B_BR + ansi.RESET + ansi.CLEAR_EOL

    <: ansi.CURSOR_RESTORE
}

function EnterContentMode() {
    bottom = _state["height"] - _state["boxHeight"]
    if bottom < 1 { bottom = 1 }
    <: ansi.SCROLL_SET(bottom)
    DrawInputBox()
    <: ansi.CURSOR_POS(bottom, 1)
}

function EnterInputMode() {
    UpdateSize()
    <: ansi.SCROLL_RESET
    bottom = _state["height"] - _state["boxHeight"]
    if bottom < 1 { bottom = 1 }
    <: ansi.CURSOR_POS(bottom, 1)
    cb = _state["onResizeCb"]
    if cb != void { cb() }
}

function Cleanup() {
    <: ansi.SCROLL_RESET
    ts = os.getTermSize()
    <: ansi.CURSOR_POS(ts["rows"], 1)
    <: ansi.SHOW_CURSOR
}
