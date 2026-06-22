# Reproduction: global symbol offset out of bounds error
# when calling class methods that use imported module functions
# through a cross-module import chain.

import json
import fs
import os

function Helper1() {
    home = os.getEnv("HOME")
    return home
}

function Helper2(path) {
    return fs.exists(path)
}

class MiniConfig {
    cache = {}
    loaded = false

    method Get() {
        if loaded { return cache }
        home = Helper1()
        exists = Helper2(home + "/.config")
        cache = {"home": home, "hasConfigDir": exists}
        loaded = true
        return cache
    }
}

_mc = MiniConfig()

function GetConfig() {
    extern _mc
    return _mc.Get()
}

# Direct inline test — should work
r = _mc.Get()
<: "inline: home=" + str(r["home"])
