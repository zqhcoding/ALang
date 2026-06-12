import style
import net
import os

# === Shared state (accessible from coroutines via shared dict) ===
# Must use a dict for mutable state shared with coroutines.
# Module-level var `_running = false` gets COPIED when co SpinnerRun() executes,
# so the coroutine sees its own copy and never sees status.Stop().
_state = {"running": false}
_frame = 0
_lastWidth = 0
_onResize = void
_userQuery = ""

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

# Check if terminal width changed since last check.
# Updates _lastWidth and returns true if resize detected.
function CheckResize() {
    w = GetTermWidth()
    if _lastWidth == 0 {
        _lastWidth = w
        return false
    }
    if w != _lastWidth {
        _lastWidth = w
        return true
    }
    return false
}

# API: check if spinner is currently animating
function IsRunning() {
    return _state["running"]
}

# API: signal spinner coroutine to stop
function Stop() {
    _state["running"] = false
}

# Register a callback invoked when terminal resize is detected during spinner animation.
# The callback is expected to redraw the banner (ui.PrintBanner).
function SetResizeCallback(fn) {
    _onResize = fn
}

# Store the current user query for redraw on resize.
function SetUserQuery(query) {
    _userQuery = query
}

function GetUserQuery() {
    return _userQuery
}

# Spinner coroutine: renders animated status line while agent is running.
# Checks terminal resize every frame (~80ms). ioctl is sub-microsecond, so
# the per-frame check is essentially free compared to the old popen approach.
# On resize: clears screen, redraws banner + input box at new width, continues spinner.
function SpinnerRun() {
    _state["running"] = true
    _lastWidth = GetTermWidth()
    i = 0
    while _state["running"] {
        w = GetTermWidth()
        if w != _lastWidth {
            _lastWidth = w
            <: style.CLEAR_SCR
            if _onResize != void {
                _onResize()
            }
            <: "\n\n"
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