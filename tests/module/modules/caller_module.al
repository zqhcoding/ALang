#!al
# Helper module that imports singleton_service and calls its wrapper functions.
# This simulates ui.al importing layout_mgr and calling RecordLine().

import singleton_service

# These functions call singleton_service's wrapper functions,
# which in turn call methods on the internal class singleton.

function RecordLogEntry(text) {
    singleton_service.AddLog(text)
}

function RecordConfigEntry(key, val) {
    singleton_service.SetConfig(key, val)
}

function SetTheName(name) {
    singleton_service.SetName(name)
}

function AddAnItem(item) {
    singleton_service.AddItem(item)
}

function PutASetting(key, val) {
    singleton_service.PutSetting(key, val)
}
