#!al
# Shared state module - used to verify module identity across different import paths

# Counter that can be incremented
_counter = 0

function IncrementCounter() {
    extern _counter
    _counter = _counter + 1
}

function GetCounter() {
    extern _counter
    return _counter
}

# List that can be appended to
_items = []

function AddItem(item) {
    extern _items
    _items.append(item)
}

function GetItems() {
    extern _items
    return _items
}

function GetItemsLen() {
    extern _items
    return _items.len
}

# Dict that can be mutated
_config = {}

function SetConfig(key, val) {
    extern _config
    _config[key] = val
}

function GetConfigLen() {
    extern _config
    return _config.len
}

function GetConfig() {
    extern _config
    return _config
}
