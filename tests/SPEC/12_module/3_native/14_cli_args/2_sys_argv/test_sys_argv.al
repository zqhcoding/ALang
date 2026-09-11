# SPEC §12.3.14.2: sys.argv (raw script arguments)
import sys

assert(sys.argv.len >= 1)
assert(sys.argv[0].endsWith("test_sys_argv.al"))
assert(type(sys.argv) == type([]))

if sys.argv.len == 1 {
    <: %"sys.argv: {sys.argv}"
}
