#!al
# Child fixture: enable one signal chosen by argv so a gated parent run can
# observe the signal-capability decision (deny, audit-allow, or grant).
import signal
import sys

signal.enableSignals([sys.argv[1]])
print("ENABLED")
