#!al
# Child fixture: enable the signal named by the first script argument so a
# gated parent run can observe the protected-signal refusal for that name.
import signal
import sys

signal.enableSignals([sys.argv[1]])
