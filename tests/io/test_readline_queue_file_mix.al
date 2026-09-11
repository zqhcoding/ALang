#!al
# Queue/file FIFO pin on a redirected REGULAR FILE (run via tests/run.sh,
# stdin = the .input file).
#
# A single-character feedInput fragment used to strand in the queue: the
# synchronous file reader bypassed the queue entirely, so the fragment was
# never consumed and every subsequent read went straight to the file. The
# reader must drain queued bytes FIRST (FIFO -- the same rule readRaw's
# sync branch follows) and only then top up from the stream.

feedInput("a")
l1 = readLine()
<: "l1=" + l1 + "\n"

l2 = readLine()
<: "l2=" + l2 + "\n"

l3 = readLine()
<: "l3Void=" + str(l3 == void) + "\n"

assert(l1 == "axyz\n", %"queued fragment must precede stream bytes (FIFO), got {l1}")
assert(l2 == "rest\n", %"the stream remainder must follow in order, got {l2}")
assert(l3 == void, %"readLine at EOF must return void, got {l3}")
<: "OK\n"
