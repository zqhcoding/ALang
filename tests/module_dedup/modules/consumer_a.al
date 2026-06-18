#!al
# Consumer module A - imports shared_state by simple name (no path prefix)
# This tests that when the parent imports 'modules/shared_state', this
# module's 'import shared_state' dedups to the same module instance.

import shared_state

function DoIncrement() {
    shared_state.IncrementCounter()
}

function DoAddItem(item) {
    shared_state.AddItem(item)
}

function DoSetConfig(key, val) {
    shared_state.SetConfig(key, val)
}

function ReadCounter() {
    return shared_state.GetCounter()
}

function ReadItemsLen() {
    return shared_state.GetItemsLen()
}

function ReadConfigLen() {
    return shared_state.GetConfigLen()
}
