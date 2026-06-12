_ESC = chr(27)
RESET = _ESC + "[0m"
BOLD  = _ESC + "[1m"
DIM   = _ESC + "[2m"

# === 24-bit Truecolor Semantic Palette ===
C_BRAND   = _ESC + "[38;2;99;149;241m"   # Blue brand
C_TEXT    = _ESC + "[38;2;255;255;255m"   # White
C_ASSIST  = _ESC + "[38;2;177;185;249m"   # Light blue-purple
C_WARN    = _ESC + "[38;2;255;184;108m"   # Amber
C_ERROR   = _ESC + "[38;2;255;77;77m"     # Bright red
C_SUCCESS = _ESC + "[38;2;80;250;123m"    # Bright green
C_MUTED   = _ESC + "[38;2;136;136;136m"   # Medium gray
C_DIM     = _ESC + "[38;2;102;102;102m"   # Dark gray

# === Unicode Symbols (UTF-8 bytes for lexer compat) ===
S_CIRCLE   = chr(226) + chr(151) + chr(143)   # ● U+25CF
S_BAR      = chr(226) + chr(150) + chr(142)   # ▎ U+258E
S_TRIANGLE = chr(226) + chr(150) + chr(182)   # ▶ U+25B6

# === Cursor and Animation Codes ===
HIDE_CURSOR = _ESC + "[?25l"
SHOW_CURSOR = _ESC + "[?25h"
CLEAR_LINE  = _ESC + "[2K\r"   # Clear entire line, move to column 0
CLEAR_EOL   = _ESC + "[K"       # Clear from cursor to end of line (no \r)
CLEAR_SCR   = _ESC + "[2J" + _ESC + "[H"  # Clear entire screen, cursor to home
CURSOR_UP   = _ESC + "[2A"     # Move cursor up 2 lines (into input box)
CURSOR_UP1  = _ESC + "[1A"     # Move cursor up 1 line
CURSOR_DOWN = _ESC + "[1B"     # Move cursor down 1 line
CURSOR_FWD  = _ESC + "[4C"     # Move cursor forward 4 columns (past "│ > ")
CURSOR_SAVE    = _ESC + "[s"       # Save cursor position
CURSOR_RESTORE = _ESC + "[u"       # Restore cursor position
CURSOR_HOME    = _ESC + "[H"       # Move cursor to (1,1)

# === Box Drawing Characters ===
B_TL = chr(226) + chr(149) + chr(173)   # ╭ U+256D
B_TR = chr(226) + chr(149) + chr(174)   # ╮ U+256E
B_BL = chr(226) + chr(149) + chr(176)   # ╰ U+2570
B_BR = chr(226) + chr(149) + chr(175)   # ╯ U+256F
B_V  = chr(226) + chr(148) + chr(130)   # │ U+2502
B_H  = chr(226) + chr(148) + chr(128)   # ─ U+2500

# === Shading Characters (for banner pixel art) ===
SH_LIGHT = chr(226) + chr(150) + chr(145)   # ░ U+2591
SH_MED   = chr(226) + chr(150) + chr(146)   # ▒ U+2592
SH_DARK  = chr(226) + chr(150) + chr(147)   # ▓ U+2593
SH_SOLID = chr(226) + chr(150) + chr(136)   # █ U+2588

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