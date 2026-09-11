import sys

assert(sys.argv.len >= 1)
assert(sys.argv[0].endsWith("test_sys_argv_opts.al"))

assert(type(sys.opts) == type({}))

if sys.argv.len == 1 {
    assert(sys.opts.len == 0)
}

<: %"argv: {sys.argv}"
<: %"opts: {sys.opts}"
<: "PASS"
