#!al
# Alias caller module - imports shared_state by simple name (without path prefix)
# Used to test file-path-based dedup in the compiler

import shared_state

function IncrementCounter() {
    shared_state.IncrementCounter()
}

function ReadCounter() {
    return shared_state.GetCounter()
}

function AddItem(item) {
    shared_state.AddItem(item)
}

function ReadItemsLen() {
    return shared_state.GetItemsLen()
}

function DoSetConfig(key, val) {
    shared_state.SetConfig(key, val)
}

function ReadConfigLen() {
    return shared_state.GetConfigLen()
}
