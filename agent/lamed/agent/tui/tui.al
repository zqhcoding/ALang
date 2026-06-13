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

function EnterContentMode() {
    bottom = _state["height"] - _state["boxHeight"]
    if bottom < 1 { bottom = 1 }
    <: ansi.SCROLL_SET(bottom)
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
