#!al
# Test: cross-module class singleton mutation visibility
#
# Scenario: A module (singleton_service) creates a class instance singleton
# with module-level wrapper functions. Another module (caller_module) imports
# singleton_service and calls its wrapper functions to mutate the singleton's
# list/dict attributes. The main script also imports singleton_service directly.
#
# Expected behavior (per language semantics):
# - All imports of the same module source should share ONE module instance
# - Mutations made via caller_module's calls should be visible when reading
#   via singleton_service directly from the main script
#
# Bug: mutations (list.append, dict[key]=val) made via the cross-module path
# are NOT visible — the singleton's state appears unchanged.

import modules/singleton_service
import modules/caller_module

# ============================================================
# Test 1: Direct call to singleton_service wrapper — should work
# ============================================================
singleton_service.AddLog("direct-1")
singleton_service.AddLog("direct-2")
assert(singleton_service.GetLogLen() == 2)
<: "Test1 PASS: direct call mutates singleton list\n"

# ============================================================
# Test 2: Cross-module call via caller_module — BUG AREA
# caller_module calls singleton_service.AddLog() internally.
# Expected: log grows. Bug: log stays at same length.
# ============================================================
caller_module.RecordLogEntry("via-caller-1")
caller_module.RecordLogEntry("via-caller-2")
caller_module.RecordLogEntry("via-caller-3")
# After 3 calls via caller_module, total log should be 2+3=5
expectedLen = 5
actualLen = singleton_service.GetLogLen()
if actualLen == expectedLen {
    <: %"Test2 PASS: cross-module list append visible (len={actualLen})\n"
} else {
    <: %"Test2 FAIL: cross-module list append NOT visible (expected={expectedLen}, actual={actualLen})\n"
    assert(false, 'cross-module list append not visible')
}

# ============================================================
# Test 3: Cross-module dict mutation via caller_module — BUG AREA
# ============================================================
singleton_service.SetConfig("direct-key", "direct-val")
assert(singleton_service.GetConfigLen() == 1)

caller_module.RecordConfigEntry("caller-key1", "caller-val1")
caller_module.RecordConfigEntry("caller-key2", "caller-val2")
expectedConfigLen = 3
actualConfigLen = singleton_service.GetConfigLen()
if actualConfigLen == expectedConfigLen {
    <: %"Test3 PASS: cross-module dict mutation visible (len={actualConfigLen})\n"
} else {
    <: %"Test3 FAIL: cross-module dict mutation NOT visible (expected={expectedConfigLen}, actual={actualConfigLen})\n"
    assert(false, 'cross-module dict mutation not visible')
}

# ============================================================
# Test 4: Cross-module class string attribute mutation — BUG AREA
# ============================================================
singleton_service.SetName("direct-name")
assert(singleton_service.GetName() == "direct-name")

caller_module.SetTheName("caller-name")
if singleton_service.GetName() == "caller-name" {
    <: "Test4 PASS: cross-module string mutation visible\n"
} else {
    <: %"Test4 FAIL: cross-module string mutation NOT visible (expected=caller-name, actual={singleton_service.GetName()})\n"
    assert(false, 'cross-module string mutation not visible')
}

# ============================================================
# Test 5: Cross-module module-level list mutation — BUG AREA
# Module-level _items.append() called via caller_module
# ============================================================
singleton_service.AddItem("direct-item-1")
assert(singleton_service.GetItemsLen() == 1)

caller_module.AddAnItem("caller-item-1")
caller_module.AddAnItem("caller-item-2")
expectedItemsLen = 3
actualItemsLen = singleton_service.GetItemsLen()
if actualItemsLen == expectedItemsLen {
    <: %"Test5 PASS: cross-module module-level list append visible (len={actualItemsLen})\n"
} else {
    <: %"Test5 FAIL: cross-module module-level list append NOT visible (expected={expectedItemsLen}, actual={actualItemsLen})\n"
    assert(false, 'cross-module module-level list append not visible')
}

# ============================================================
# Test 6: Cross-module module-level dict mutation — BUG AREA
# Module-level _settings[key]=val called via caller_module
# ============================================================
singleton_service.PutSetting("direct-k", "direct-v")
assert(singleton_service.GetSettingsLen() == 1)

caller_module.PutASetting("caller-k1", "caller-v1")
caller_module.PutASetting("caller-k2", "caller-v2")
expectedSettingsLen = 3
actualSettingsLen = singleton_service.GetSettingsLen()
if actualSettingsLen == expectedSettingsLen {
    <: %"Test6 PASS: cross-module module-level dict mutation visible (len={actualSettingsLen})\n"
} else {
    <: %"Test6 FAIL: cross-module module-level dict mutation NOT visible (expected={expectedSettingsLen}, actual={actualSettingsLen})\n"
    assert(false, 'cross-module module-level dict mutation not visible')
}

# ============================================================
# Test 7: Verify data content (not just length)
# ============================================================
logData = singleton_service.GetLog()
expectedEntries = ["direct-1", "direct-2", "via-caller-1", "via-caller-2", "via-caller-3"]
if logData.len == expectedEntries.len {
    allMatch = true
    i = 0
    while i < logData.len {
        if logData[i] != expectedEntries[i] {
            allMatch = false
            <: %"Test7 FAIL: log[{i}] mismatch (expected={expectedEntries[i]}, actual={logData[i]})\n"
            assert(false, 'log entry content mismatch')
        }
        i = i + 1
    }
    if allMatch {
        <: "Test7 PASS: log data content matches\n"
    }
} else {
    <: %"Test7 SKIP: log length mismatch (len={logData.len}), cannot verify content\n"
    assert(false, 'log length mismatch, cannot verify')
}

<: "=== Cross-module singleton mutation tests complete ===\n"
