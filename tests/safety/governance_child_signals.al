#!al
# Probe for the doors-open signal contract: protected signals enable cleanly
# under --no-eval, and eval stays gated.
import capability
import signal

signal.enableSignals(["SIGUSR1"])
<: "USR1-OK"
signal.enableSignals(["SIGTERM"])
<: "TERM-OK"
if capability.query("eval") {
    <: "EVAL-ALLOWED"
} else {
    <: "EVAL-DENIED"
}
