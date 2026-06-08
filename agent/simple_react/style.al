_ESC = chr(27)
ANSI_RESET = _ESC + "[0m"
ANSI_BOLD = _ESC + "[1m"
ANSI_DIM = _ESC + "[2m"
ANSI_CYAN = _ESC + "[36m"
ANSI_YELLOW = _ESC + "[33m"
ANSI_GREEN = _ESC + "[32m"
ANSI_BLUE = _ESC + "[34m"
ANSI_RED = _ESC + "[31m"
ANSI_GRAY = _ESC + "[90m"

function ColorPrint(color, text) {
    <: color + text + ANSI_RESET
}

function ColorPrintBold(color, text) {
    <: ANSI_BOLD + color + text + ANSI_RESET
}

function SafeSlice(s, maxLen) {
    if s.len <= maxLen {
        return s
    }
    end = maxLen
    while end > 0 {
        byteVal = ord(s[end - 1])
        if byteVal < -64 {
            end = end - 1
        } else {
            break
        }
    }
    if end > 0 {
        byteVal = ord(s[end - 1])
        if byteVal < 0 {
            end = end - 1
        }
    }
    if end == 0 {
        end = maxLen
    }
    return s.slice(0, end)
}
