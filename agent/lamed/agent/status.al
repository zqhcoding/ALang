import style
import net
import os
import tui/tui

# === Shared state (accessible from coroutines via shared dict) ===
# Must use a dict for mutable state shared with coroutines.
# Module-level var `_running = false` gets COPIED when co SpinnerRun() executes,
# so the coroutine sees its own copy and never sees status.Stop().
_state = {"running": false}
_frame = 0

# Spinner frames (UTF-8 bytes for lexer compat)
_S_F0 = chr(226) + chr(157) + chr(137)  # ❉ U+2749
_S_F1 = chr(226) + chr(156) + chr(187)  # ✻ U+273B
_S_F2 = chr(226) + chr(156) + chr(190)  # ✾ U+273E
_S_F3 = chr(226) + chr(157) + chr(139)  # ❋ U+274B
_FRAMES = [_S_F0, _S_F1, _S_F2, _S_F3]

function _RenderStatus(frame) {
    return style.DIM + "  " + frame + " Thinking..." + style.RESET
}

function GetTermWidth() {
    try {
        ts = os.getTermSize()
        cols = ts["cols"]
        if cols >= 40 { return cols }
    } catch e {}
    return 80
}

# API: check if spinner is currently animating
function IsRunning() {
    return _state["running"]
}

# API: signal spinner coroutine to stop
function Stop() {
    _state["running"] = false
}

# Spinner coroutine: renders animated status line while agent is running.
# Checks terminal resize every frame (~80ms). ioctl is sub-microsecond, so
# the per-frame check is essentially free compared to the old popen approach.
# On resize: just updates _lastWidth and starts a fresh spinner line.
# Does NOT use CLEAR_SCR — that would destroy the input box and output.
function SpinnerRun() {
    _state["running"] = true
    i = 0
    while _state["running"] {
        tui.UpdateSize()
        if tui.WidthChanged() {
            tui.RedrawFixedBox()
        }
        _frame = i
        f = _FRAMES[i % _FRAMES.len]
        <: style.CLEAR_LINE + _RenderStatus(f)
        i = i + 1
        net.sleep(80)
    }
}

# Log a formatted content line with status line re-rendered below it.
# Takes a fully formatted string (including ANSI and newline).
# Called from ui functions when in animated mode.
function Log(formattedLine) {
    f = _FRAMES[_frame % _FRAMES.len]
    <: style.CLEAR_LINE + formattedLine + _RenderStatus(f)
}