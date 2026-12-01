#!al
# JIT guard: a method returning an object must hand consumers a masked
# pointer. The compiled call path stages the raw slot data (kTagObject |
# pointer) into the result register; with the mask missing, the first
# inlined consumer (a chained method call, an attr read or a list subscript
# on the result) dereferenced the tag bits and died with a SIGSEGV whose
# fault address carried the 0xFFF1 prefix. AL_JIT=0 keeps the interpreter
# path green by construction; the loop below is hot enough to compile and
# inline the calls, so the run only survives when the tag bits come off.
class Box {
    v = 0
    function Get() {
        return v
    }
    function SetBump(n) {
        v = v + n
        return this
    }
}

class Factory {
    b = void
    l = void
    # Bodies stay past the recorder's inline threshold (simple bodies of up
    # to 15 instructions inline into the caller's trace, which masks the
    # raw-result register flow), so the calls below dispatch through the
    # compiled call path whose result register the consumers read directly.
    function Init() {
        b = Box()
        b.v = 3
        i = 0
        while i < 6 {
            i = i + 1
        }
        return b
    }
    function MakeBox() {
        n = Box()
        n.v = 3
        i = 0
        while i < 6 {
            i = i + 1
        }
        return n
    }
    function MakeList() {
        a = [1, 2]
        i = 0
        while i < 6 {
            a.append(i)
            i = i + 1
        }
        return a
    }
}

f = Factory()
box = f.Init()

# 1. Chained call: the raw fallback-call result (IR_VOID slot bits, tag
#    still on) is the receiver of the next compiled call.
i = 0
s = 0
while i < 60000 {
    s = s + f.MakeBox().Get()
    i = i + 1
}
assert(s == 180000, "chained object-return calls kept working, got: " + str(s))

# 1b. Attr read on the raw result: the object operand of the attr load.
i = 0
s = 0
while i < 60000 {
    s = s + f.MakeBox().v
    i = i + 1
}
assert(s == 180000, "attr read on an object-return result kept working, got: " + str(s))

# 1c. Attr write through the raw result's object operand: the store targets
#     a discarded temporary, so completion is the contract (any tag-bit
#     dereference faults the process before the loop finishes).
i = 0
while i < 60000 {
    f.MakeBox().v = i
    i = i + 1
}
assert(i == 60000, "attr write through an object-return result completed")

# 2. Result as a subscript entity WITHOUT a var round trip: the result
#    register is dereferenced inline by the list-subscript lowering (the
#    entity load reads [reg, #listDataOff] in emitted code - the exact
#    shape that faulted on the tag bits before the mask existed).
factoryList = Factory()
factoryList.l = [7, 8, 9]
i = 0
s = 0
while i < 60000 {
    s = s + factoryList.MakeList()[0]
    i = i + 1
}
assert(s == 60000, "subscript on an object-return result kept working, got: " + str(s))

# 2b. Var-store round trip: the store re-tags and the load strips, pinning
#     the stored-value path too.
holder = [1, 2, 3]
i = 0
s = 0
while i < 60000 {
    x = f.Init()
    holder[1] = x.Get()
    s = s + holder[1]
    i = i + 1
}
assert(s == 180000, "subscript on a stored object-return result kept working, got: " + str(s))

# 3. Same-register round trip: SetBump returns this; the next call must
#    resolve the receiver through a masked pointer (stored var loads strip
#    the tag at load time - this loop pins that path too).
i = 0
s = 0
while i < 60000 {
    box.SetBump(1)
    s = s + box.Get()
    i = i + 1
}
assert(s == 3 * 60000 + 60000 * 60001 / 2, "self-returning method kept working, got: " + str(s))
assert(box.v == 3 + 60000, "bumped attr value intact, got: " + str(box.v))
<: "GUARD-OK: object-returning methods hand masked pointers to consumers"
