#!al
# Child fixture: enable one ordinary signal so a gated parent run can
# observe the signal capability decision for that name. The concrete name
# is platform-shaped: Windows has no SIGHUP, and its console-event analog
# is SIGBREAK.
import signal
import sys

name = sys.platform == "windows" ? "SIGBREAK" : "SIGHUP"
signal.enableSignals([name])
print("ENABLED")
