#!al
# readLine over a bare-CR / mixed line-ending redirected REGULAR FILE (run
# via tests/run.sh, stdin = the .input file).
#
# The queue path (Windows/macOS event delivery) terminates a line on \n, \r,
# or a \r\n/\n\r pair. The synchronous file reader must apply the SAME rule
# via LineTerminatorLen -- pre-fix it split only on \n, so a bare-CR
# terminated line was read as one giant line and the two platforms
# disagreed on the same input.

l1 = readLine()
l2 = readLine()
l3 = readLine()
l4 = readLine()

<: "l1=" + l1 + "\n"
<: "l2=" + l2 + "\n"
<: "l3=" + l3 + "\n"
<: "l4Void=" + str(l4 == void) + "\n"

assert(l1 == "alpha", %"bare CR terminates the line and is stripped, got {l1}")
assert(l2 == "beta", %"LF-terminated line strips its terminator, got {l2}")
assert(l3 == "omega", %"terminator-less last fragment is bare, got {l3}")
assert(l4 == void, %"readLine at EOF must return void, got {l4}")
<: "OK\n"
