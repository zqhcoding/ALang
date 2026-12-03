#!al
# Probe for the gated-SystemExit contract: argv selects the entry point and
# whether the run is gated (the parent passes the flag).
import sys

mode = sys.argv[1]
try {
    if mode == "gated" {
        sys.exit(3)
    } else {
        sys.exit(0)
    }
} catch e : SystemExit {
    <: "CAUGHT-SYSEXIT"
}
<: "still-running"
