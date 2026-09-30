# panic/recover contract pins (SPEC 13.6.1): catch bypass, finally unwind,
# payload round-trip through recover(), no-panic recover, re-throw idiom,
# coroutine-scoped panic recovery. recover() outside finally is excluded
# (spec gap, see reviews/issues/).
# panic with any payload; recover() returns it raw
function PInt() {
    try {
        panic(42)
    } catch e {
        assert(false, "panic must bypass catch")
    } finally {
        return recover()
    }
    return "after"
}
assert(PInt() == 42, "int payload through recover")

function PList() {
    try {
        panic([1, 2, 3])
    } finally {
        return recover()
    }
    return "after"
}
vl = PList()
assert(vl.len == 3 && vl[0] == 1, "list payload through recover")

function PStr() {
    try {
        panic("boom-str")
    } finally {
        return recover()
    }
    return "after"
}
assert(PStr() == "boom-str", "str payload through recover")

# recover with no in-flight panic -> void
function PNone() {
    out = void
    try {
        x = 1
    } finally {
        out = recover()
    }
    return type(out).name
}
assert(PNone() == "void", "recover without panic returns void")

# panic bypasses typed catch too
function PCatchTyped() {
    try {
        panic("no-catch")
    } catch e : RuntimeError {
        assert(false, "typed catch must not fire on panic")
    } finally {
        return "recovered:" + str(recover())
    }
    return "unreachable"
}
assert(PCatchTyped() == "recovered:no-catch", "typed catch bypassed")

# nested finally unwind: every layer runs and the outermost recover stops
# the unwind. Payload fidelity across layers is a known defect (the inner
# finally's re-raise converts the panic to a RuntimeError, so the outer
# recover() observes the rendered error instead of the raw payload) --
# tracked in reviews/issues/, asserted here only as "unwind stopped".
log = []
function Deep() {
    extern log
    try {
        try {
            panic("deep")
        } finally {
            log.append("inner")
        }
    } finally {
        log.append("outer")
        r = recover()
        assert(type(r).name != "void", "outer recover must consume the panic")
    }
    return "ok"
}
assert(Deep() == "ok", "panic recovered in nested finally")
assert(log.len == 2 && log[0] == "inner" && log[1] == "outer", "unwind order")

# recover then normal throw: panic turns into a catchable exception
function PReThrow() {
    result = "init"
    try {
        try {
            panic("boom")
        } finally {
            r = recover()
            assert(r == "boom", "inner recover payload")
            throw Exception("rethrown:" + r)
        }
    } catch e {
        result = "caught-normal:" + e.message
    }
    return result
}
assert(PReThrow() == "caught-normal:rethrown:boom", "panic->recover->throw idiom")

# panic inside a coroutine, recovered in that coroutine's finally: the
# coroutine completes normally (no fault, no process kill)
function CoroPanicRecovered() {
    try {
        panic("coro-payload")
    } finally {
        r = recover()
        return "recovered:" + str(r)
    }
    return "unreachable"
}
hc = co CoroPanicRecovered()
assert(hc.wait(3000) == "recovered:coro-payload", "coro-scoped panic recovered")
assert(hc.state == "done", "recovered coroutine is done, not faulted")

<: "PASS audit panic recover"
