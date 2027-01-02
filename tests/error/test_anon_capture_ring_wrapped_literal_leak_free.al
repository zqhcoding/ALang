import gc
import os
import sys

# Guard: an anonymous function that reads the name of the variable holding it
# must not retain memory per creation, whatever expression wraps the function
# literal on the right-hand side. The direct literal form is covered by
# test_anon_capture_ring_leak_free.al and its multiple-assignment twin; a
# conditional or a short-circuit operand form of the same literal skipped the
# holder registration and kept about 125 bytes per creation in every collector
# mode. Each shape churns 40000 creations per round; a leak grows the resident
# footprint by about 5 MB per round, so a round-to-round growth above 512 KB
# after the warm-up rounds is a failure.
function MakeSingleTernary() {
    a = true ? function() { return a } : 0
    return a
}
function MakeMultiTernary() {
    a, b = [true ? function() { return a } : 0, 1]
    return a
}
function MakeSingleShortCircuit() {
    a = true && function() { return a }
    return a
}
function MakeMultiShortCircuit() {
    a, b = [true && function() { return a }, 1]
    return a
}

function Churn(maker) {
    i = 0
    while i < 40000 {
        g = maker()
        i += 1
    }
    gc.collect("full")
}

function RssKb() {
    return sys.processMemory(os.pid()).rssKb
}

function FootprintSettles(maker) {
    previous = RssKb()
    for round : range(8) {
        Churn(maker)
        current = RssKb()
        if round >= 3 && current - previous <= 512 {
            return true
        }
        previous = current
    }
    return false
}

shapes = [["single target, conditional operand", MakeSingleTernary],
          ["multiple targets, conditional operand", MakeMultiTernary],
          ["single target, short-circuit operand", MakeSingleShortCircuit],
          ["multiple targets, short-circuit operand", MakeMultiShortCircuit]]
for shape : shapes {
    assert(FootprintSettles(shape[1]),
           "anonymous self-reference ring retains process memory (" + shape[0] + ")")
}
println("PASS anonymous self-reference rings in wrapped literals are leak-free")
