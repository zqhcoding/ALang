#!al
# Mixing hazard pin on a redirected REGULAR FILE (run via tests/run.sh,
# stdin = the .al.input file).
#
# Repro for the std::cin buffered-getline hazard: readLine/readInputLine
# used std::getline(std::cin), whose streambuf pre-reads PAST the line into
# its internal buffer; a following readRaw reads the fd directly with
# ::read and never sees the buffered bytes -- data loss. After the
# ReadByte-based line reader (no std::cin in the read paths) the file
# position is exact: readLine consumes "line1\n", and readRaw continues at
# 'A' of the remainder "ABCD".
#
# Also pins the deterministic file continuation + EOF: after the remainder
# is consumed, readRaw returns void (POSIX: fd EOF; Windows: the closed
# pipe sentinel + inputClosed_).
#
# NOTE: interleaving feedInput with redirected-file bytes has NO defined
# relative order (the queue is FIFO by arrival; pipe chunks arrive via the
# platform callback while file bytes are read on demand) -- such mixed
# ordering is deliberately NOT asserted here.

l = readLine()
<: "l=" + str(l) + "\n"

b1 = readRaw(1)
<: "b1=" + str(b1) + "\n"

b3 = readRaw(3)
<: "b3=" + str(b3) + "\n"

b4 = readRaw(1)
<: "b4Void=" + str(b4 == void) + "\n"

assert(l == "line1\n", %"readLine must keep its terminator, got {l}")
assert(b1 == "A", %"readRaw after readLine must continue at the file remainder (cin buffer must not swallow bytes), got {b1}")
assert(b3 == "BCD", %"the file remainder must arrive in order, got {b3}")
assert(b4 == void, %"readRaw at file EOF must return void, got {b4}")
<: "OK\n"
