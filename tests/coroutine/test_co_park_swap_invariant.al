#!al
# Park/swap invariant guard: short coroutines that park (sleep 0), fault
# through try/catch, and complete, under stress slicing plus forced GC
# rounds (pinned via this test's .env). Drives the park-save vs re-dispatch
# window: a coroutine's operand stack is swapped out on park and must not
# be re-dispatched until the save completes - a dispatch racing the save
# starts the slice on an empty hf->stack (frame invariant bust,
# [FRAMESWAP] hf->stack.size()==0 with stackDepth==1).
#
# Status: RED (expected failure) until the park/claim handshake fix lands.
# The bust aborts the process under the frame invariant guard - a clean
# "PASS" line on stdout is the green signal.

import time

i = 0
while i < 40 {
    wg = waitGroup()
    wg.add(6)
    j = 0
    while j < 6 {
        co function() {
            time.sleep(0)
            k = 0
            while k < 12 {
                if k % 4 == 0 {
                    try {
                        throw Exception("drill")
                    } catch e {
                        junk = %"caught-{k}-{j}"
                    }
                } else {
                    junk = %"pad-{i}-{j}-{k}"
                }
                k += 1
            }
            time.sleep(0)
            wg.done()
        }
        j += 1
    }
    wg.wait()
    i += 1
}
<: "PASS test_co_park_swap_invariant rounds=40"
