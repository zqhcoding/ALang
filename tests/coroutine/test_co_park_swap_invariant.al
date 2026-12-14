#!al
# Park/swap invariant guard: short coroutines that park (sleep 0), fault
# through try/catch, and complete, under stress slicing plus forced GC
# rounds (pinned via this test's .env). Drives the park-save vs re-dispatch
# window: a coroutine's operand stack is swapped out on park and must not
# be re-dispatched until the save completes - a dispatch racing the save
# starts the slice on an empty hf->stack (frame invariant bust,
# [FRAMESWAP] hf->stack.size()==0 with stackDepth==1).
#
# The loop counters reach each coroutine as arguments. A coroutine that
# reads a captured loop binding after its park, while the main coroutine
# advances that binding, is an unsynchronized access to shared state, and
# ThreadSanitizer reports it as a data race. Each coroutine therefore reads
# the values from its own parameters.

import time

i = 0
while i < 40 {
    wg = waitGroup()
    wg.add(6)
    j = 0
    while j < 6 {
        co function(round, slot) {
            time.sleep(0)
            k = 0
            while k < 12 {
                if k % 4 == 0 {
                    try {
                        throw Exception("drill")
                    } catch e {
                        junk = %"caught-{k}-{slot}"
                    }
                } else {
                    junk = %"pad-{round}-{slot}-{k}"
                }
                k += 1
            }
            time.sleep(0)
            wg.done()
        }(i, j)
        j += 1
    }
    wg.wait()
    i += 1
}
<: "PASS test_co_park_swap_invariant rounds=40"
