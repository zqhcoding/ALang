#!al
# Helper module: class singleton with module-level wrapper functions
# Tests whether class mutation (list/dict append, subscript assign)
# is visible across module boundaries when called via wrapper functions.

class Service {
    log = []
    config = {}
    name = "initial"

    method AddLog(entry) {
        log.append(entry)
    }

    method SetConfig(key, val) {
        config[key] = val
    }

    method GetLogLen() {
        return log.len
    }

    method GetConfigLen() {
        return config.len
    }

    method GetLog() {
        return log
    }

    method GetConfig() {
        return config
    }

    method SetName(newName) {
        name = newName
    }

    method GetName() {
        return name
    }
}

# Module-level singleton instance
_svc = Service()

# Module-level wrapper functions that delegate to the singleton
function AddLog(entry) {
    extern _svc
    _svc.AddLog(entry)
}

function SetConfig(key, val) {
    extern _svc
    _svc.SetConfig(key, val)
}

function GetLogLen() {
    extern _svc
    return _svc.GetLogLen()
}

function GetConfigLen() {
    extern _svc
    return _svc.GetConfigLen()
}

function GetLog() {
    extern _svc
    return _svc.GetLog()
}

function GetConfig() {
    extern _svc
    return _svc.GetConfig()
}

function SetName(newName) {
    extern _svc
    _svc.SetName(newName)
}

function GetName() {
    extern _svc
    return _svc.GetName()
}

# Also expose direct variable mutation via module-level functions
_items = []

function AddItem(item) {
    extern _items
    _items.append(item)
}

function GetItemsLen() {
    extern _items
    return _items.len
}

function GetItems() {
    extern _items
    return _items
}

_settings = {}

function PutSetting(key, val) {
    extern _settings
    _settings[key] = val
}

function GetSettingsLen() {
    extern _settings
    return _settings.len
}

function GetSettings() {
    extern _settings
    return _settings
}
