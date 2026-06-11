import os
import _config

_ESC = chr(27)
_RESET = _ESC + "[0m"
_COLOR = _ESC + "[34m"

_LIGHT = chr(226) + chr(150) + chr(145)  # ░ U+2591
_MED = chr(226) + chr(150) + chr(146)    # ▒ U+2592
_DARK = chr(226) + chr(150) + chr(147)   # ▓ U+2593
_SOLID = chr(226) + chr(150) + chr(136)  # █ U+2588

_M = [
    /*
    [1, 1, 1, 2, 4, 2, 1, 1, 1],
    [1, 1, 3, 4, 2, 4, 3, 1, 1],
    [1, 1, 3, 4, 2, 4, 3, 1, 1]
    */

    # More 3D effect
    [0, 0, 1, 4, 3, 1, 1, 0, 0],
    [0, 0, 4, 2, 1, 4, 2, 0, 0],
    [0, 0, 4, 2, 1, 4, 2, 0, 0]
]

_TEXT = [
    "Λ-gent",
    "",
    ""
]

_TEXT_COLOR = [
    _ESC + "[36m",
    _ESC + "[32m",
    _ESC + "[34m"
]

function PrintShade(idx) {
    <: _COLOR
    if idx == 1 { <: _LIGHT }
    if idx == 2 { <: _MED }
    if idx == 3 { <: _DARK }
    if idx == 4 { <: _SOLID }
    <: _RESET
}

function ShowBanner() {
    _TEXT[0] = "Λ-gent"

    _cfg = _config.GetConfig()
    if _cfg.has("defaultProvider") && _cfg["defaultProvider"] != void {
        _provName = _cfg["defaultProvider"]
    } else {
        _provName = void
    }
    _modelName = _config.GetActiveModel()
    if _modelName != void && _provName != void {
        _TEXT[1] = _modelName + " · " + _provName
    } else {
        _TEXT[1] = "(no config)"
    }

    cwd = os.getCwd()
    home = os.getEnv("HOME")
    if home != void && cwd.startsWith(home) {
        cwd = "~" + cwd.slice(home.len, cwd.len)
    }
    _TEXT[2] = cwd

    for r : range(3) {
        for p : range(9) {
            shadeIdx = _M[r][p]
            if shadeIdx > 0 {
                PrintShade(shadeIdx)
            } else {
                <: " "
            }
        }
        <: "   "
        <: _TEXT_COLOR[r]
        <: _TEXT[r]
        <: _RESET
        <: chr(10)
    }
}
