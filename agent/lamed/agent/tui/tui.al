import ansi
import input
import os

_width = 0
_height = 0
_boxHeight = 3
_onResizeCb = void

function Init() {
    ts = os.getTermSize()
    _width = ts["cols"]
    _height = ts["rows"]
}

function GetWidth() { return _width }

function GetHeight() { return _height }

function ContentHeight() { return _height - _boxHeight }

function OnResize(cb) { _onResizeCb = cb }

function UpdateSize() {
    try {
        ts = os.getTermSize()
        _width = ts["cols"]
        _height = ts["rows"]
    } catch e {}
}

function HandleResize() {
    UpdateSize()
    if _onResizeCb != void { _onResizeCb() }
}

function EnterContentMode() {
    bottom = _height - _boxHeight
    if bottom < 1 { bottom = 1 }
    <: ansi.SCROLL_SET(bottom)
    <: ansi.CURSOR_POS(bottom, 1)
}

function EnterInputMode() {
    <: ansi.SCROLL_RESET
    if _onResizeCb != void { _onResizeCb() }
}

function Cleanup() {
    <: ansi.SCROLL_RESET
    <: ansi.SHOW_CURSOR
}
