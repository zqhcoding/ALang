#!al
# The compiled dict subscript helpers bypass the observation layer unless
# they check the tracked flag. A trace is recorded against an untracked
# dict; when the same compiled trace later stores into an observed dict,
# the helper must side-exit so the interpreter re-executes the store with
# its write event (op, key, value, oldValue). Interpreter (--jit=disable)
# and default JIT must both pass.

function hotStore(d, k, v) {
    i = 0
    while i < 6 {
        d[k] = v + i
        i += 1
    }
    return d[k]
}

function hotLoad(d, k) {
    acc = 0
    i = 0
    while i < 6 {
        acc += d[k]
        i += 1
    }
    return acc
}

# Record the traces against untracked int-keyed dicts.
plain = {}
_ = hotStore(plain, 1, 10)
assert(plain[1] == 15, "the compiled store writes the last value")
_ = hotLoad(plain, 1)
assert(plain[1] == 15, "the compiled load reads the stored value")

# The compiled traces now run against an observed dict: every store must
# produce a write event with the operation name and the replaced value.
observed = {1: 0}
events = []
observed.observeWrite(function(c, op, key, nv, old) {
    events.append(op + ":" + str(key) + "=" + str(nv) + "/" + str(old))
})
_ = hotStore(observed, 1, 10)
assert(events.len == 6, "every compiled store raises an event, got " + str(events))
assert(events[0] == "set:1=10/0" && events[5] == "set:1=15/14",
       "the compiled store reports set with the replaced value, got " + str(events[0]) + " / " + str(events[5]))
events.clear()
_ = hotStore(observed, 2, 10)
assert(events.len == 6 && events[0] == "add:2=10/void",
       "a compiled store on a new key reports add, got " + str(events[0]))
events.clear()
_ = hotLoad(observed, 1)
assert(events.len == 0, "the compiled load side-exits on an observed dict without raising a write event")

<: "PASS container observe jit dict store"
