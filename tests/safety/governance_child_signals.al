#!al
# Probe for the doors-open signal contract: the runtime-reserved dump signals
# (SIGUSR1/SIGUSR2) refuse enable even with every resource door open, the
# protected termination signals enable cleanly under --no-eval, and eval
# stays gated.
import capability
import signal

usr1 = "USR1-ENABLED"
try {
    signal.enableSignals(["SIGUSR1"])
} catch e {
    if str(e).contains("cannot be waited") {
        usr1 = "USR1-REFUSED-RESERVED"
    } else {
        usr1 = "USR1-REFUSED-GATE"
    }
}
<: usr1
try {
    signal.enableSignals(["SIGTERM"])
    <: "TERM-OK"
} catch e {
    # Windows consoles cannot wait on SIGTERM; the doors-open enable itself
    # is what the contract pins, and the unknown-name refusal on that
    # platform is not a gate denial.
    if str(e).contains("cannot be waited") {
        <: "TERM-SKIP-WINDOWS"
    } else {
        <: "TERM-ERR"
    }
}
if capability.query("eval") {
    <: "EVAL-ALLOWED"
} else {
    <: "EVAL-DENIED"
}
