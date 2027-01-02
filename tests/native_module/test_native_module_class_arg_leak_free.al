#!al
# Guard: a class value passed to a native function is borrowed for the duration
# of the call only. Every call hands the native side a function reference for
# the class and keeps the class callable alive for that reference; both must be
# released when the call scope ends unless the native side retained the value.
# Each round makes 50000 calls that retain and then release the class value; a
# leak grows the resident footprint by about 5 MB per round, so a round-to-round
# growth above 2048 KB after the warm-up rounds is a failure.

import api_probe_mod as probe
import gc
import os
import sys

class ProbeKlass {
    function Value() {
        return 7
    }
}

function RssKb() {
    return sys.processMemory(os.pid()).rssKb
}

function Churn(count) {
    i = 0
    while i < count {
        assert(probe.retainRelease(ProbeKlass) == 0, "Retain then Release of a class value must succeed")
        i += 1
    }
    gc.collect("full")
}

function FootprintSettles() {
    previous = RssKb()
    for round : range(6) {
        Churn(50000)
        current = RssKb()
        if round >= 2 && current - previous <= 2048 {
            return true
        }
        previous = current
    }
    return false
}

assert(FootprintSettles(), "a class value handed to a native call is not released after the call")
print("PASS class values handed to native calls are released with the call scope")
