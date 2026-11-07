# test_deep_recursion_module_call_rebind.al -- regression: a caller-stack
# reference captured BEFORE PushFrame dangled once the executor's frame
# array reallocated. The first realloc lands exactly at the coroutine's
# shell pre-allocation boundary (a sliced coroutine's stack is pre-sized to
# 32 frames at slice end), so a coroutine-driven recursion crossing that
# depth, with an imported module-function call in the loop body, read a
# freed frame stack: the arg-pop index underflowed, memory before the
# buffer was corrupted, and the trailing SlotStack growth died with an
# opaque std::bad_alloc. CallCode, InstDoCall and the direct-call fast
# path now re-derive the caller stack after PushFrame; this test drives
# the same shape past two array-growth boundaries inside a coroutine and
# verifies the results end to end.

import time
import rebind_helper as RH

FAIL = 0

function Check(name, cond) {
    extern FAIL
    if cond {
        print("PASS " + name)
    } else {
        print("FAIL " + name)
        FAIL += 1
    }
    return void
}

class Walker {
    maxDepth = 100
    out = []

    function Walk(dir, rel, depth) {
        if depth > this.maxDepth {
            return void
        }
        names = ["a"]
        for nm : names {
            full = RH.JoinPath(dir, nm)
            rel2 = nm
            if rel != "" {
                rel2 = rel + "/" + nm
            }
            this.out.append({"abs": full, "rel": rel2, "depth": depth})
            this.Walk(full, rel2, depth + 1)
        }
        return void
    }
}

w = Walker()
h = co { w.Walk("/root", "", 1) }
i = 0
while i < 5000 && w.out.len < 100 {
    time.sleep(0.01)
    i += 1
}
Check("all depths walked", w.out.len == 100)
Check("final depth reached", w.out[w.out.len - 1]["depth"] == 100)
expected = "/root"
i = 0
while i < 100 {
    expected += "/a"
    i += 1
}
Check("path chain intact", w.out[99]["abs"] == expected)
Check("no failures", FAIL == 0)
if FAIL > 0 {
    exit(1)
}
exit(0)
