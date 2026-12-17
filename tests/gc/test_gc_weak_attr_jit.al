#!al
# Guard (weak attribute through the JIT constructor path): the interpreter's
# InstNewObject wraps positional constructor arguments landing on `weak`
# attributes; the JIT-compiled construction must do the same. The holders
# are built inside a function-frame loop (module-frame loops stay
# interpreted) and escape through the return value: container and attribute
# stores abort trace recording, so returning the holder is the observable
# way a compiled construction reaches the caller. Pre-fix, every returned
# holder kept its payload alive through the unwrapped weak attribute.
# The death assertions settle a round first (the known transient-unit
# delay), like the other weak guards.

import time

class Payload {
    tag = 0
}

class Holder {
    weak t
}

function MakeOne(n) {
    h = void
    i = 0
    while i < n {
        p = Payload()
        h = Holder(p)
        i += 1
    }
    return h
}

results = []
c = 0
while c < 30 {
    results.append(MakeOne(20000))
    c += 1
}

time.sleep(0.05)
k = 0
while k < 20000 {
    t = {"a": k}
    k += 1
}
time.sleep(0.05)
k = 0
while k < 20000 {
    t = {"a": k}
    k += 1
}

i = 0
while i < len(results) {
    assert(results[i].t == void,
           "the returned holder's weak attribute must not keep the payload alive (index " + str(i) + ")")
    i += 1
}

print("PASS gc/weak-attr-jit-ctor\n")
