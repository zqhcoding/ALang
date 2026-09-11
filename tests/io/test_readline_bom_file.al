#!al
# readLine over a BOM-led redirected REGULAR FILE (run via tests/run.sh,
# stdin = the .al.input file).
#
# The .input starts with a UTF-8 BOM (EF BB BF). The synchronous file reader
# must strip it from the stream-sourced bytes -- the std::getline-based
# readers used to strip it on POSIX and the Windows event callback strips
# per chunk -- otherwise the BOM bytes leak into the first line's value and
# the result diverges across platforms.

l1 = readLine()
l2 = readLine()
l3 = readLine()

<: "l1=" + l1 + "\n"
<: "l2=" + l2 + "\n"
<: "l3Void=" + str(l3 == void) + "\n"

assert(l1 == "bom-line\n", %"first line must not contain the UTF-8 BOM, got {l1}")
assert(l2 == "tail", %"second line is a terminator-less fragment, got {l2}")
assert(l3 == void, %"readLine at EOF must return void, got {l3}")
<: "OK\n"
