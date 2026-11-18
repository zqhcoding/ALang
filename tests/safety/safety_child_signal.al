#!al
# Child fixture: enable one signal so a gated parent run can observe the
# signal capability decision for that name.
import signal

signal.enableSignals(["SIGHUP"])
print("ENABLED")
