import ansi
import input
import os

_state = {"width": 0, "height": 0, "boxHeight": 3, "onResizeCb": void, "lastWidth": 0}

function Init() {
    ts = os.getTermSize()
    _state["width"] = ts["cols"]
    _state["height"] = ts["rows"]
    _state["lastWidth"] = ts["cols"]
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

function WidthChanged() {
    changed = _state["width"] != _state["lastWidth"]
    _state["lastWidth"] = _state["width"]
    return changed
}

function HandleResize() {
    UpdateSize()
    cb = _state["onResizeCb"]
    if cb != void { cb() }
}

# Draw a locked input box in the fixed area below the scroll region.
# Shows "> Thinking..." and stays visible during agent processing.
function DrawLockedBox(w) {
    if w < 4 { w = 80 }
    inner = w - 2
    C = ansi.RGB(136, 136, 136)

    # Top border
    line = C + ansi.B_TL
    i = 0
    while i < inner {
        line = line + ansi.B_H
        i = i + 1
    }
    line = line + ansi.B_TR + ansi.RESET + ansi.CLEAR_EOL + "\n"
    <: line

    # Content line
    <: C + ansi.B_V + ansi.RESET + " "
    <: ansi.DIM + "> Thinking..." + ansi.RESET
    j = 14
    while j < inner {
        <: " "
        j = j + 1
    }
    <: C + ansi.B_V + ansi.RESET + ansi.CLEAR_EOL + "\n"

    # Bottom border
    line = C + ansi.B_BL
    k = 0
    while k < inner {
        line = line + ansi.B_H
        k = k + 1
    }
    line = line + ansi.B_BR + ansi.RESET + ansi.CLEAR_EOL + "\n"
    <: line
}

function RedrawFixedBox() {
    w = _state["width"]
    bh = _state["boxHeight"]
    topRow = _state["height"] - bh + 1
    <: ansi.CURSOR_SAVE
    <: ansi.CURSOR_POS(topRow, 1)
    DrawLockedBox(w)
    <: ansi.CURSOR_RESTORE
}

function EnterContentMode() {
    bottom = _state["height"] - _state["boxHeight"]
    if bottom < 1 { bottom = 1 }
    <: ansi.SCROLL_SET(bottom)
    <: ansi.CURSOR_POS(bottom, 1)
    RedrawFixedBox()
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
