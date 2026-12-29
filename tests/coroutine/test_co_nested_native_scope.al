# Test: nested native module calls in coroutine must not double-free
# strdup'd strings or over-GcUnref objects.
#
# Bug 1 (strdup double-free): thread-local s_langSlotOwnedStrings tracks
# strdup'd strings from ConvertVmSlotToLangSlot. When a native module
# method with string args runs inside another native call (e.g., http.serve
# handler calls json.parse), the inner CleanupUnconsumedArgs frees ALL
# entries in s_langSlotOwnedStrings — including strings from the outer call.
# On outer CleanupUnconsumedArgs, CleanupLangSlotArgs double-frees.
#
# Bug 2 (LANG_SLOT_OBJECT over-GcUnref): ConvertLangSlotToVmSlot for
# LANG_SLOT_OBJECT called GcRef then GcUnref (net zero refcount change),
# but the Slot destructor also GcUnref'd. This over-decremented the
# object's refcount when the result was the same object as an arg.
#
# Fix: PushLangSlotScope/PopLangSlotScope scopes the tracking sets per
# native call. Remove extra GcUnref in LANG_SLOT_OBJECT conversion.

import json
import os
import time

# Test 1: json.parse inside a coroutine (native call with string arg)
function JsonWorker() {
    data = json.parse("{\"key\": \"value\"}")
    return data.get("key")
}

c1 = co JsonWorker()
result1 = c1.result
assert(result1 == "value")

# Test 2: multiple nested native calls — json.parse → json.stringify cycle
function NestedJsonWorker() {
    d = json.parse("{\"a\": 1, \"b\": 2}")
    s = json.stringify(d)
    d2 = json.parse(s)
    return d2.get("a")
}

c2 = co NestedJsonWorker()
result2 = c2.result
assert(result2 == 1)

# Test 3: os.popen with string arg inside coroutine
function PopenWorker() {
    result = os.popen("echo nested_native", "r")
    return result
}

c3 = co PopenWorker()
result3 = c3.result.replace("\r\n", "\n")
assert(result3 == "nested_native\n")

# Test 4: stress test — repeated native calls with string args
# to force malloc address reuse (triggers double-free on reused addresses)
for i : range(20) {
    d = json.parse("{\"n\": " + str(i) + "}")
    assert(d.get("n") == i)
}

# Test 5: coroutine that calls native methods on dict (built-in, not module)
# dict.get with string key creates strdup in inner InstCallMethod context
cfg = {"host": "127.0.0.1", "port": 8080}
function DictMethodWorker() {
    h = cfg.get("host")
    p = cfg.get("port")
    return h + ":" + str(p)
}

c4 = co DictMethodWorker()
result4 = c4.result
assert(result4 == "127.0.0.1:8080")

<: "PASS"
