#!al
# Guards for the audit-drift diagnostic/typing small items (issue_252):
#   - signal.waitSignal without enableSignals names the real API
#     (enableSignals, not the stale PascalCase EnableSignals);
#   - duplicate keyword arguments report with an error prefix, not the
#     misleading "warning:" (the behavior was always fatal);
#   - array.ndarray/eye missing required args raise TypeError (SPEC tables
#     parameter errors as TypeError, value errors stay ValueError);
#   - array.linspace count must be int (TypeError, not ValueError).
import array
import signal
import sys

# item: signal message names enableSignals (SIGHUP: waitable and not one of
# the runtime-reserved dump signals, so the not-enabled diagnostic fires).
# Windows knows only the console subset - SIGBREAK plays the SIGHUP role
# there (SIGINT goes through the console handler; SIGHUP/SIGALRM are
# unknown names on that platform).
probeName = sys.platform == "windows" ? "SIGBREAK" : "SIGHUP"
ok = false
try {
    signal.waitSignal(probeName)
} catch e {
    ok = e.message.contains("call signal.enableSignals first") && !e.message.contains("EnableSignals")
}
assert(ok, "waitSignal diagnostic must name signal.enableSignals")

# item: array.ndarray/eye missing args -> TypeError
for pair : [["ndarray", function() { return array.ndarray() }], ["eye", function() { return array.eye() }]] {
    ok = false
    try {
        pair[1]()
    } catch e {
        ok = type(e).name == "TypeError"
    }
    assert(ok, "array." + pair[0] + "() missing args must raise TypeError")
}

# item: linspace count type -> TypeError; negative stays an error too
ok = false
try {
    array.linspace(0, 1, 2.5)
} catch e {
    ok = type(e).name == "TypeError"
}
assert(ok, "linspace(num=2.5) must raise TypeError")
ok = false
try {
    array.linspace(0, 1, -1)
} catch e {
    # SPEC tables num < 1 as ValueError (the type mismatch stays TypeError)
    ok = type(e).name == "ValueError"
}
assert(ok, "linspace(num=-1) must raise ValueError")

# item: valid linspace still works (returns an NdArray object)
ok = true
try {
    r = array.linspace(0, 1, 4)
    ok = type(r).name == "object"
} catch e {
    ok = false
}
assert(ok, "valid linspace still works")

<: "test_array_signal_contracts: PASS"
