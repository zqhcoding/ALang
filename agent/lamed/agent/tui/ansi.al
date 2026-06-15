ESC = chr(27)

RESET       = ESC + "[0m"
BOLD        = ESC + "[1m"
DIM         = ESC + "[2m"
ITALIC      = ESC + "[3m"
UNDERLINE   = ESC + "[4m"

HIDE_CURSOR = ESC + "[?25l"
SHOW_CURSOR = ESC + "[?25h"

CURSOR_UP1  = ESC + "[1A"
CURSOR_UP2  = ESC + "[2A"
CURSOR_DOWN1 = ESC + "[1B"
CURSOR_FWD4 = ESC + "[4C"
CURSOR_SAVE    = ESC + "[s"
CURSOR_RESTORE = ESC + "[u"
CURSOR_HOME    = ESC + "[H"

function CURSOR_UP(n) { return ESC + "[" + n + "A" }
function CURSOR_DOWN(n) { return ESC + "[" + n + "B" }
function CURSOR_FWD(n) { return ESC + "[" + n + "C" }
function CURSOR_BACK(n) { return ESC + "[" + n + "D" }
function CURSOR_POS(y, x) { return ESC + "[" + y + ";" + x + "H" }
function SCROLL_SET(bottom) { return ESC + "[1;" + bottom + "r" }

SCROLL_RESET = ESC + "[r"
CLEAR_LINE = ESC + "[2K\r"
CLEAR_EOL  = ESC + "[K"
CLEAR_SCR  = ESC + "[2J" + ESC + "[H"

B_TL = chr(9581)   # ╭ rounded top-left
B_TR = chr(9582)   # ╮ rounded top-right
B_BL = chr(9584)   # ╰ rounded bottom-left
B_BR = chr(9583)   # ╯ rounded bottom-right
B_V  = chr(9474)   # │ vertical line
B_H  = chr(9472)   # ─ horizontal line

S_CIRCLE   = chr(9679)   # ● circle
S_BAR      = chr(9614)   # ▎ bar (left 7/8 block)
S_TRIANGLE = chr(9654)   # ▶ play triangle

SH_LIGHT = chr(9617)   # ░ light shade
SH_MED   = chr(9618)   # ▒ medium shade
SH_DARK  = chr(9619)   # ▓ dark shade
SH_SOLID = chr(9608)   # █ full block

# Table grid drawing chars (light box intersections)
TB_TJ_TOP = chr(9516)   # ┬ top T-junction
TB_BJ_BOT = chr(9524)   # ┴ bottom T-junction
TB_TJ     = chr(9500)   # ├ left T-junction
TB_BJ     = chr(9508)   # ┤ right T-junction
TB_X      = chr(9532)   # ┼ cross intersection

# Scrollbar block chars
SB_UPPER = chr(9600)   # ▀ upper half block
SB_LOWER = chr(9604)   # ▄ lower half block
SB_LEFT  = chr(9612)   # ▌ left half block
SB_RIGHT = chr(9616)   # ▐ right half block

function RGB(r, g, b) { return ESC + "[38;2;" + r + ";" + g + ";" + b + "m" }
function BGRGB(r, g, b) { return ESC + "[48;2;" + r + ";" + g + ";" + b + "m" }

_F0 = chr(10057)   # ❉ U+2749
_F1 = chr(10043)   # ✻ U+273B
_F2 = chr(10046)   # ✾ U+273E
_F3 = chr(10059)   # ❋ U+274B
S_FRAMES = [_F0, _F1, _F2, _F3]
