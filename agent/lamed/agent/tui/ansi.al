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

B_TL = chr(226) + chr(149) + chr(173)
B_TR = chr(226) + chr(149) + chr(174)
B_BL = chr(226) + chr(149) + chr(176)
B_BR = chr(226) + chr(149) + chr(175)
B_V  = chr(226) + chr(148) + chr(130)
B_H  = chr(226) + chr(148) + chr(128)

S_CIRCLE   = chr(226) + chr(151) + chr(143)
S_BAR      = chr(226) + chr(150) + chr(142)
S_TRIANGLE = chr(226) + chr(150) + chr(182)

SH_LIGHT = chr(226) + chr(150) + chr(145)
SH_MED   = chr(226) + chr(150) + chr(146)
SH_DARK  = chr(226) + chr(150) + chr(147)
SH_SOLID = chr(226) + chr(150) + chr(136)

# Table grid drawing chars (light box intersections)
TB_TJ_TOP = chr(226) + chr(148) + chr(172)   # ┬ top T-junction
TB_BJ_BOT = chr(226) + chr(148) + chr(180)   # ┴ bottom T-junction
TB_TJ     = chr(226) + chr(148) + chr(156)   # ├ left T-junction
TB_BJ     = chr(226) + chr(148) + chr(164)   # ┤ right T-junction
TB_X      = chr(226) + chr(148) + chr(188)   # ┼ cross intersection

# Scrollbar block chars
SB_UPPER = chr(226) + chr(150) + chr(128)    # ▀ upper half block
SB_LOWER = chr(226) + chr(150) + chr(132)    # ▄ lower half block
SB_LEFT  = chr(226) + chr(150) + chr(140)    # ▌ left half block
SB_RIGHT = chr(226) + chr(150) + chr(144)    # ▐ right half block

function RGB(r, g, b) { return ESC + "[38;2;" + r + ";" + g + ";" + b + "m" }
function BGRGB(r, g, b) { return ESC + "[48;2;" + r + ";" + g + ";" + b + "m" }

_F0 = chr(226) + chr(157) + chr(137)
_F1 = chr(226) + chr(156) + chr(187)
_F2 = chr(226) + chr(156) + chr(190)
_F3 = chr(226) + chr(157) + chr(139)
S_FRAMES = [_F0, _F1, _F2, _F3]
