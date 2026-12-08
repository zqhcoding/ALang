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
signal.enableSignals(["SIGTERM"])
<: "TERM-OK"
if capability.query("eval") {
    <: "EVAL-ALLOWED"
} else {
    <: "EVAL-DENIED"
}
