# SPEC §12.3.14.3: sys.opts (named options dict)
import sys

assert(type(sys.opts) == type({}))
assert(sys.opts.len == 0)

<: %"sys.opts: {sys.opts}"
