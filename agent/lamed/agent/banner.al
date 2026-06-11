import os
import _config

_M = [
    [0, 0, 1, 4, 3, 1, 1, 0, 0],
    [0, 0, 4, 2, 1, 4, 2, 0, 0],
    [0, 0, 4, 2, 1, 4, 2, 0, 0]
]

function GetBannerData() {
    _TEXT = ["Λ-gent", "", ""]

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

    return {"matrix": _M, "text": _TEXT}
}