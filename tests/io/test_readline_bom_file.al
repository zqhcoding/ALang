#!al
# readLine over a BOM-led redirected REGULAR FILE (run via tests/run.sh,
# stdin = the .al.input file).
#
# The .input starts with a UTF-8 BOM (EF BB BF). The synchronous file reader
# strips it from the assembled first line; the event-loop callback strips it
# at the stream head across chunk boundaries (a byte-mode pipe read may split
# the 3-byte BOM across two reads). Either way the BOM bytes must not leak
# into the first line's value.

l1 = readLine()
l2 = readLine()
l3 = readLine()

<: "l1=" + l1 + "\n"
<: "l2=" + l2 + "\n"
<: "l3Void=" + str(l3 == void) + "\n"

assert(l1 == "bom-line", %"first line must not contain the BOM or terminator, got {l1}")
assert(l2 == "tail", %"second line is a terminator-less fragment, got {l2}")
assert(l3 == void, %"readLine at EOF must return void, got {l3}")
<: "OK\n"
