# ALang callbacks invoked through the native->VM bridge (VM::CallFunctionAndReturn)
# must handle their OWN internal try/catch without corrupting the native call's
# result slot.
#
# list.map/filter/reduce, dict.map/filter/reduce and set.map/filter execute
# their ALang callback via VM::CallFunctionAndReturn, as do native-module
# callbacks (http.post chunkCb, pty handlers, ...). An exception thrown inside
# the callback and caught by the callback itself used to escape that helper:
# the callback frame stayed pushed, the enclosing dispatch loop's handler
# search resumed execution INSIDE the abandoned frame, and the callback's
# eventual return value was pushed where the native call's own result belongs.
# Observed shapes: [1, 2, 3].map(cb) returned the int 2 (the first callback
# return) instead of the mapped list, and http.post with a chunkCb that
# catches internally returned the callback's bool instead of the Response
# object ("expected object slot for LoadAttr, got: bool").

PASS = 0
FAIL = 0

function check(name, cond) {
    extern PASS
    extern FAIL
    if cond {
        PASS = PASS + 1
        <: "  PASS: " + name + "\n"
    } else {
        FAIL = FAIL + 1
        <: "  FAIL: " + name + "\n"
    }
}

# Exception-safe result inspectors: a corrupted (polluted) result slot can
# hold ANY value, so reading .len/.has/subscripts on it may itself throw.
# These helpers turn every mismatch shape into a comparable string.

function ListCheck(v, want) {
    try {
        if type(v).name != "list" {
            return "type:" + type(v).name
        }
        if v.len != want.len {
            return "len:" + str(v.len)
        }
        for i : range(want.len) {
            if v[i] != want[i] {
                return "elem" + str(i)
            }
        }
        return "ok"
    } catch e {
        return "throw:" + str(e)
    }
}

function DictCheck(v, want) {
    try {
        if type(v).name != "dict" {
            return "type:" + type(v).name
        }
        if v.len != want.len {
            return "len:" + str(v.len)
        }
        for k : want.keys() {
            if !v.has(k) {
                return "missing:" + k
            }
            if v[k] != want[k] {
                return "val:" + k
            }
        }
        return "ok"
    } catch e {
        return "throw:" + str(e)
    }
}

function SetCheck(v, wantLen, members) {
    try {
        if type(v).name != "set" {
            return "type:" + type(v).name
        }
        if v.len != wantLen {
            return "len:" + str(v.len)
        }
        for m : members {
            if !v.has(m) {
                return "missing:" + str(m)
            }
        }
        return "ok"
    } catch e {
        return "throw:" + str(e)
    }
}

# --- 1. list.map: callback catches a user-thrown string internally ---
mapCaught = 0
function MapCatchCb(x) {
    extern mapCaught
    try {
        throw "inner-boom"
    } catch e {
        mapCaught = mapCaught + 1
    }
    return x * 2
}

m1 = [1, 2, 3].map(MapCatchCb)
check("list.map internal catch: caught 3 times", mapCaught == 3)
check("list.map internal catch: values mapped", ListCheck(m1, [2, 4, 6]) == "ok")
check("list.map internal catch: mismatch detail is " + ListCheck(m1, [2, 4, 6]), ListCheck(m1, [2, 4, 6]) == "ok")

# --- 2. list.filter: callback catches a runtime error internally ---
filtVisited = 0
function FilterCatchCb(x) {
    extern filtVisited
    filtVisited = filtVisited + 1
    try {
        d = {}
        d["missing"]
    } catch e {
        # swallow the runtime error, keep the predicate answer
    }
    return x > 1
}

f1 = [1, 2, 3].filter(FilterCatchCb)
check("list.filter internal catch: all elements visited", filtVisited == 3)
check("list.filter internal catch: predicate applied", ListCheck(f1, [2, 3]) == "ok")

# --- 3. list.reduce: callback catches internally, accumulation continues ---
redCaught = 0
function ReduceCatchCb(acc, x) {
    extern redCaught
    try {
        throw "red-boom"
    } catch e {
        redCaught = redCaught + 1
    }
    return acc + x
}

rd1 = [1, 2, 3, 4].reduce(ReduceCatchCb, 100)
check("list.reduce internal catch: caught 4 times", redCaught == 4)
check("list.reduce internal catch: accumulated sum", rd1 == 110)

# --- 4. catch only on the second element: processing must not stop ---
secondOnly = {"calls": 0, "caught": 0}
function SecondOnlyCb(x) {
    extern secondOnly
    secondOnly["calls"] = secondOnly["calls"] + 1
    if secondOnly["calls"] == 2 {
        try {
            throw "only-second"
        } catch e {
            secondOnly["caught"] = secondOnly["caught"] + 1
        }
    }
    return x * 10
}

m2 = [1, 2, 3].map(SecondOnlyCb)
check("catch on 2nd element: all elements processed", secondOnly["calls"] == 3)
check("catch on 2nd element: caught exactly once", secondOnly["caught"] == 1)
check("catch on 2nd element: full mapped list", ListCheck(m2, [10, 20, 30]) == "ok")

# --- 5. the caught value is usable inside the callback ---
caughtVal = ""
function CatchValueCb(x) {
    extern caughtVal
    try {
        throw "payload-" + str(x)
    } catch e {
        caughtVal = str(e)
    }
    return x
}

[7].map(CatchValueCb)
check("caught value readable inside callback", caughtVal == "payload-7")

# --- 6. typed catch inside the callback ---
typedHit = false
otherHit = false
function TypedCatchCb(x) {
    extern typedHit
    extern otherHit
    try {
        throw "typed"
    } catch e : str {
        typedHit = true
    } catch e {
        otherHit = true
    }
    return x
}

[1].map(TypedCatchCb)
check("typed catch str matches inside callback", typedHit && !otherHit)

# --- 7. the catch body may call another function that catches internally ---
nestedCaught = 0
function InnerQuiet(x) {
    extern nestedCaught
    try {
        throw "deep"
    } catch e {
        nestedCaught = nestedCaught + 1
    }
    return x
}

function NestedCatchCb(x) {
    try {
        throw "outer"
    } catch e {
        InnerQuiet(x)
    }
    return x + 1
}

m3 = [1, 2].map(NestedCatchCb)
check("nested internal catch: inner callback caught", nestedCaught == 2)
check("nested internal catch: map result intact", ListCheck(m3, [2, 3]) == "ok")

# --- 8. rethrow from the catch body escapes the callback, catchable outside ---
escaped = ""
try {
    [1, 2, 3].map(function(x) {
        try {
            throw "first"
        } catch e {
            throw "second:" + str(e)
        }
    })
} catch e {
    escaped = str(e)
}
check("catch-body rethrow escapes to the caller", escaped == "second:first")

# --- 9. finally (no catch) inside the callback: finally runs, error escapes ---
finRan = 0
finGot = ""
function FinCb(x) {
    extern finRan
    try {
        throw "fin-boom"
    } finally {
        finRan = finRan + 1
    }
    return x
}

try {
    [1].map(FinCb)
} catch e {
    finGot = str(e)
}
check("finally inside callback ran", finRan == 1)
check("finally inside callback: exception still escapes", finGot == "fin-boom")

# --- 10. caller-region try around the call stays inert for internal catches ---
callerCaught = false
m4 = void
try {
    m4 = [1, 2].map(MapCatchCb)
} catch e {
    callerCaught = true
}
check("internal catch does not leak into the caller's try", !callerCaught)
check("caller try around internal catch: result intact", ListCheck(m4, [2, 4]) == "ok")

# --- 11. dict.map / dict.filter / dict.reduce with internal catches ---
dmCaught = 0
function DictMapCb(k, v) {
    extern dmCaught
    try {
        throw "dict-boom"
    } catch e {
        dmCaught = dmCaught + 1
    }
    return v * 2
}

d1 = {"a": 1, "b": 2}.map(DictMapCb)
check("dict.map internal catch: callback ran twice", dmCaught == 2)
check("dict.map internal catch: mapped values", DictCheck(d1, {"a": 2, "b": 4}) == "ok")

function DictFilterCb(k, v) {
    try {
        d = {}
        d["missing"]
    } catch e {
        # swallow
    }
    return v > 1
}

d2 = {"a": 1, "b": 2, "c": 3}.filter(DictFilterCb)
check("dict.filter internal catch: predicate applied", DictCheck(d2, {"b": 2, "c": 3}) == "ok")

drCaught = 0
function DictReduceCb(acc, k, v) {
    extern drCaught
    try {
        throw "dr-boom"
    } catch e {
        drCaught = drCaught + 1
    }
    return acc + v
}

d3 = {"a": 1, "b": 2}.reduce(DictReduceCb, 10)
check("dict.reduce internal catch: accumulated", drCaught == 2 && d3 == 13)

# --- 12. set.map / set.filter with internal catches ---
smCaught = 0
function SetMapCb(x) {
    extern smCaught
    try {
        throw "set-boom"
    } catch e {
        smCaught = smCaught + 1
    }
    return x * 2
}

s1 = {1, 2, 3}.map(SetMapCb)
check("set.map internal catch: caught 3 times", smCaught == 3)
check("set.map internal catch: mapped set", SetCheck(s1, 3, [2, 4, 6]) == "ok")

function SetFilterCb(x) {
    try {
        throw "sf-boom"
    } catch e {
        # swallow
    }
    return x > 1
}

s2 = {1, 2, 3}.filter(SetFilterCb)
check("set.filter internal catch: filtered set", SetCheck(s2, 2, [2, 3]) == "ok")

# --- 13. same shape inside a coroutine (separate frame stack) ---
coState = {"boom": false}
function CoCatchCb(x) {
    extern coState
    try {
        d = {}
        d["missing"]
    } catch e {
        coState["boom"] = true
    }
    return x * 2
}

function CoMapTask() {
    m = [1, 2, 3].map(CoCatchCb)
    out = "type:" + type(m).name
    try {
        out = type(m).name + ":" + str(m[0]) + "," + str(m[1]) + "," + str(m[2])
    } catch e {
        # polluted result slot: keep the type description for the check below
    }
    return out
}

c13 = co CoMapTask()
check("coroutine map internal catch: full result", c13.result == "list:2,4,6")
check("coroutine map internal catch: catch observed", coState["boom"])

<: %"\n{str(PASS)} passed, {str(FAIL)} failed\n"
if FAIL > 0 {
    <: "FAIL\n"
    exit(1)
}
<: "PASS\n"
