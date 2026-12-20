#!al
# Guard: os.isAtty is the camelCase alias of os.isatty - same arity, same
# result on the same fd, and both never throw for closed/out-of-range fds.
import os

assert(type(os.isatty()).name == "bool")
assert(type(os.isAtty()).name == "bool")
assert(os.isatty() == os.isAtty(), "the alias matches the original on stdin")
assert(os.isatty(0) == os.isAtty(0), "the alias matches on fd 0")
assert(os.isatty(999) == false, "out-of-range fd returns false, not an error")
assert(os.isAtty(999) == false, "the alias returns false for an out-of-range fd too")

<: "os-atty-alias PASS"
