#!al
# Guard: fs handle edge contracts. readLine stops the visible line at an
# embedded NUL byte (the rest of the physical line after the NUL is not
# reprocessed and the next readLine continues with the following line),
# keeps and strips CRLF endings per the keepNewline flag, returns lines
# longer than the 4KB read chunk intact, rejects write and writeBytes after
# close with the not-open OSError, auto-clamps the stdio position to the new
# size after truncate (a pre-truncate position past the size becomes the
# size), and two coroutines sharing one handle collect every line exactly
# once (each short line is one locked stdio read, so the aggregate is the
# whole file).
import fs
import os

failures = ""

# Arm 1: readLine stops at an embedded NUL; the remainder is not reprocessed.
p = os.tmpDir() + "/probe_fs_guard_nul.txt"
fs.writeFile(p, "a" + chr(0) + "b\nline2\n")
h = fs.open(p, "r")
l1 = h.readLine()
l2 = h.readLine()
l3 = h.readLine()
if str(l1) != "a" || str(l2) != "line2\n" || l3 != void {
    failures += "NUL-in-line readLine broke; got: " + str(l1) + ", " + str(l2) + ", " + str(l3) + "; "
}
h.close()
fs.removeFile(p)

# Arm 2: CRLF endings - keepNewline=true keeps the pair, false strips both.
p2 = os.tmpDir() + "/probe_fs_guard_crlf.txt"
fs.writeFile(p2, "one\r\ntwo\r\nthree")
h2 = fs.open(p2, "r")
if h2.readLine(true) != "one\r\n" || h2.readLine(true) != "two\r\n" || h2.readLine(true) != "three" {
    failures += "CRLF keep broke; "
}
h2.seek(0)
if h2.readLine(false) != "one" || h2.readLine(false) != "two" || h2.readLine(false) != "three" {
    failures += "CRLF strip broke; "
}
h2.close()
fs.removeFile(p2)

# Arm 3: a single line longer than the 4KB read chunk survives intact.
p3 = os.tmpDir() + "/probe_fs_guard_big.txt"
fs.writeFile(p3, "x".repeat(5000) + "\nend\n")
h3 = fs.open(p3, "r")
big = h3.readLine()
if big.len != 5001 {
    failures += "long-line readLine broke; got len " + str(big.len) + "; "
}
if h3.readLine() != "end\n" {
    failures += "the line after the long line broke; "
}
h3.close()
fs.removeFile(p3)

# Arm 4: write and writeBytes after close raise the not-open OSError.
p4 = os.tmpDir() + "/probe_fs_guard_closed.txt"
fs.writeFile(p4, "x")
h4 = fs.open(p4, "r")
h4.close()
raised = false
try {
    h4.write("y")
} catch e : OSError {
    raised = str(e).contains("not open")
}
if !raised {
    failures += "write after close must raise the not-open OSError; "
}
raised = false
try {
    h4.writeBytes(b"y")
} catch e : OSError {
    raised = str(e).contains("not open")
}
if !raised {
    failures += "writeBytes after close must raise the not-open OSError; "
}
fs.removeFile(p4)

# Arm 5: truncate auto-clamps the position to the new size.
p5 = os.tmpDir() + "/probe_fs_guard_trunc.txt"
h5 = fs.open(p5, "w+")
h5.write("ABCD")
h5.seek(4)
h5.truncate(2)
if h5.tell() != 2 {
    failures += "truncate must clamp the position to the new size; got " + str(h5.tell()) + "; "
}
if h5.read() != "" {
    failures += "reading at the clamped position must hit EOF; "
}
h5.close()
fs.removeFile(p5)

# Arm 6: two coroutines share one handle and collect every line exactly once.
p6 = os.tmpDir() + "/probe_fs_guard_shared.txt"
expected = []
content = ""
for i : range(100) {
    expected.append("line" + str(i) + "\n")
    content += "line" + str(i) + "\n"
}
fs.writeFile(p6, content)

function HandleWorker(hd) {
    lines = []
    l = hd.readLine()
    while l != void {
        lines.append(l)
        l = hd.readLine()
    }
    return lines
}
sh = fs.open(p6, "r")
w1 = co HandleWorker(sh)
w2 = co HandleWorker(sh)
partA = w1.wait(10000)
partB = w2.wait(10000)
merged = partA + partB
merged.sort()
expected.sort()
if merged.len != 100 {
    failures += "shared-handle walk lost lines; got " + str(merged.len) + "; "
}
if str(merged) != str(expected) {
    failures += "shared-handle walk corrupted line content; "
}
sh.close()
fs.removeFile(p6)

assert(failures == "", failures)
<: "test_fs_handle_edge_lines: PASS"
