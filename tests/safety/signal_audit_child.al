#!al
# Child fixture: enable the signals named by argv[1] (comma separated) so a
# gated parent run can observe the signal-capability decision (deny,
# audit-allow, or grant) and the audit event granularity per signal.
import signal
import sys

signal.enableSignals(sys.argv[1].split(","))
print("ENABLED")
