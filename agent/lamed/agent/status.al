import style
import net

# === Shared state (accessible from coroutines via module scope) ===
_running = false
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

# API: check if spinner is currently animating
function IsRunning() {
    return _running
}

# API: signal spinner coroutine to stop
function Stop() {
    _running = false
}

# Spinner coroutine: renders animated status line while agent is running
function SpinnerRun() {
    _running = true
    i = 0
    while _running {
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
    <: style.CLEAR_LINE
    <: formattedLine
    f = _FRAMES[_frame % _FRAMES.len]
    <: _RenderStatus(f)
}