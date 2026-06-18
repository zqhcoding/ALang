#!al
# Consumer module B - imports shared_state by simple name
# Used in diamond test to verify B sees mutations made via A.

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

function GetConfig() {
    return shared_state.GetConfig()
}
