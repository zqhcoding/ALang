#!al
# readLine() at EOF under a redirected REGULAR FILE (run via tests/run.sh,
# stdin = the .al.input file).
#
# Repro for the cross-platform stdin defect class:
#   - macOS (pre-fix): readRaw/readLine/input/InstStdCin gated their
#     regular-file sync fallback on WatchFd FAILURE, but kqueue ACCEPTS
#     vnode registration (ret == 0) -- data reads are delivered by the
#     initial edge, and the final EOF read parked in kevent() forever
#     (runner TIMEOUT). Only readRaw was fixed; this test pins readLine.
#   - Linux/Windows (pre-fix): the EOF read returned "" instead of void --
#     the EOF contract was not unified across paths.
#
# Contract (post-fix, all platforms): readLine returns each line WITH its
# terminator; the terminator-less last fragment as-is; and **void at EOF**.
# The file has NO trailing newline on its last line on purpose: the EOF read
# is the one that used to hang.

l1 = readLine()
<: "l1=" + str(l1) + "\n"
l2 = readLine()
<: "l2=" + str(l2) + "\n"
l3 = readLine()
<: "l3Void=" + str(l3 == void) + "\n"

assert(l1 == "first\n", %"line 1 must keep its terminator, got {l1}")
assert(l2 == "second", %"line 2 is a terminator-less fragment, got {l2}")
assert(l3 == void, %"readLine at EOF must return void, got {l3}")
<: "OK\n"
