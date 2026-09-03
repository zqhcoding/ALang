# Test: nested native module calls must not double-free strdup'd strings.
#
# Bug: thread-local s_langSlotOwnedStrings tracked strdup'd strings from
# ConvertVmSlotToLangSlot. When http.serve() dispatches a request, the
# handler runs inside the native call. If the handler itself calls another
# native module method (json.parse, os.getEnv, etc.), that inner call's
# CleanupUnconsumedArgs iterates s_langSlotOwnedStrings and frees ALL
# remaining entries — including strings created by the outer call. When the
# outer call later runs CleanupUnconsumedArgs, its CleanupLangSlotArgs
# tries to free the same string again: double-free.
#
# The fix: PushLangSlotScope/PopLangSlotScope saves and restores the
# tracking sets around each native call invocation, so inner cleanup
# only frees strings owned by the inner call level.

import http
import json
import time

# Handler that calls a native module method (json.parse) with a string arg.
# This creates a nested native call: http.serve → HandleRequest → json.parse.
# The string arg to json.parse is strdup'd and tracked in s_langSlotOwnedStrings.
# Before the fix, CleanupUnconsumedArgs for json.parse would also free strings
# from the outer http.serve call, causing double-free when http.serve cleanup runs.
function HandleNestedNative(req) {
    p = req.get("path")
    if p == "/json" {
        # json.parse is a native module call with a string argument.
        # This triggers ConvertVmSlotToLangSlot → strdup → s_langSlotOwnedStrings.
        result = json.parse("{\"status\": \"ok\"}")
        return json.stringify(result)
    }
    if p == "/echo" {
        body = req.get("body")
        if body == void { body = "" }
        return body
    }
    return "unknown path: " + p
}

function ServeTask() {
    http.serve("127.0.0.1", 18998, HandleNestedNative)
}

# Start server in coroutine
co ServeTask()
time.sleep(0.1)

# Trigger the nested native call path: /json calls json.parse inside handler
result1 = http.get("http://127.0.0.1:18998/json")
<: result1.body
parsed = json.parse(result1.body)
assert(parsed.get("status") == "ok")

# Multiple requests to stress the allocator (reuse freed addresses)
for i : range(5) {
    r = http.get("http://127.0.0.1:18998/echo")
    assert(r.body == "")
}

# Verify dict.get with string key also works (another native method with string arg)
result2 = http.get("http://127.0.0.1:18998/json")
parsed2 = json.parse(result2.body)
assert(parsed2.get("status") == "ok")

# http.close with a non-ptr argument throws TypeError (SPEC §12.3.0/§12.3.3)
try {
    http.close(void)
    assert(false, "http.close(void) should throw TypeError")
} catch e : TypeError {
    assert(true)
}

<: "PASS"
