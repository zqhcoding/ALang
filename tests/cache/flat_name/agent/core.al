# Nested module imported by the shared "agent/core" module below.
# When "agent/core" is imported from a directory OUTSIDE the module tree
# (i.e. not under the entry script's directory), the canonical module
# name of "middle/deep" is flattened to just "deep" (basename-only),
# losing the "middle/" path segment.
import middle/deep

x = deep.val

function get() {
    return deep.val
}