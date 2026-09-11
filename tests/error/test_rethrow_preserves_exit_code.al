#!al
# A bare `throw` inside a top-level catch must re-raise the live exception
# intact: SystemExit keeps its class name and .code, so the process exits
# with the requested code (cleanup-then-exit idiom) instead of collapsing
# into exit 1 with an empty RuntimeError.
import sys
try {
    sys.exit(3)
} catch e {
    throw
}
