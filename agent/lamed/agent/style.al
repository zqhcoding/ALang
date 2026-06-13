import tui/ansi

# === 24-bit Truecolor Semantic Palette ===
C_BRAND   = ansi.RGB(99, 149, 241)       # Blue brand
C_TEXT    = ansi.RGB(255, 255, 255)       # White
C_ASSIST  = ansi.RGB(177, 185, 249)       # Light blue-purple
C_WARN    = ansi.RGB(255, 184, 108)       # Amber
C_ERROR   = ansi.RGB(255, 77, 77)         # Bright red
C_SUCCESS = ansi.RGB(80, 250, 123)        # Bright green
C_MUTED   = ansi.RGB(136, 136, 136)       # Medium gray
C_DIM     = ansi.RGB(102, 102, 102)       # Dark gray

# === Unicode Symbols (UTF-8 bytes for lexer compat) ===
S_CIRCLE   = ansi.S_CIRCLE
S_BAR      = ansi.S_BAR
S_TRIANGLE = ansi.S_TRIANGLE

# === Cursor and Animation Codes ===
HIDE_CURSOR = ansi.HIDE_CURSOR
SHOW_CURSOR = ansi.SHOW_CURSOR
CLEAR_LINE  = ansi.CLEAR_LINE
CLEAR_EOL   = ansi.CLEAR_EOL
CLEAR_SCR   = ansi.CLEAR_SCR
CURSOR_UP   = ansi.CURSOR_UP2
CURSOR_UP1  = ansi.CURSOR_UP1
CURSOR_DOWN = ansi.CURSOR_DOWN1
CURSOR_FWD  = ansi.CURSOR_FWD4
CURSOR_SAVE    = ansi.CURSOR_SAVE
CURSOR_RESTORE = ansi.CURSOR_RESTORE
CURSOR_HOME    = ansi.CURSOR_HOME

# === Box Drawing Characters ===
B_TL = ansi.B_TL
B_TR = ansi.B_TR
B_BL = ansi.B_BL
B_BR = ansi.B_BR
B_V  = ansi.B_V
B_H  = ansi.B_H

# === Shading Characters (for banner pixel art) ===
SH_LIGHT = ansi.SH_LIGHT
SH_MED   = ansi.SH_MED
SH_DARK  = ansi.SH_DARK
SH_SOLID = ansi.SH_SOLID

# === Re-export ansi constants used externally ===
RESET = ansi.RESET
BOLD  = ansi.BOLD
DIM   = ansi.DIM

# === Low-level Output Helpers ===
function Print(color, text) {
    <: color + text + RESET
}

function PrintBold(color, text) {
    <: BOLD + color + text + RESET
}

function PrintDim(color, text) {
    <: DIM + color + text + RESET
}
