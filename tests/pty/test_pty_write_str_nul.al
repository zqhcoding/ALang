#!al
# pty.write must stage str payloads length-aware. The str branch reads the
# slot's strLen tail field (LangSlotStrLen), so a str with embedded NUL
# bytes reports and delivers every byte - same contract the bytes branch
# already had on the POSIX side. Before the length-aware native string
# staging (reviews/issues/issue_283 family) the str branch used strlen and
# truncated at the first NUL: write("a\0b") returned 1 instead of 3.
#
# Asserts the returned byte count only (the authoritative staging contract);
# child-terminal echo of NUL bytes is not asserted - ConPTY's input parser
# may drop them after delivery (see tests/pty/test_pty_conpty_repaint_key_delivery.al).
import pty
import sys
import time

function spawnShell() {
    if sys.platform == "windows" {
        return pty.spawn(["cmd.exe"], 30, 100)
    }
    return pty.spawn(["/bin/sh"], 30, 100)
}

sh = spawnShell()
time.sleep(0.2)

n = sh.write("a\x00bc")
assert(n == 4, %"pty.write str should deliver 4 bytes, returned: {n}")

n2 = sh.write("x\x00")
assert(n2 == 2, %"pty.write str trailing NUL should deliver 2 bytes, returned: {n2}")

sh.write("exit\r\n")
deadline = time.timeMs() + 5000
while time.timeMs() < deadline && sh.poll() {
    sh.read(50)
}
if sh.poll() {
    # ConPTY input delivery is lossy while the child is producing output
    # (the DA1 comments in the adapter), so the exit line may not have
    # landed. Force the teardown instead of blocking wait() forever -
    # wait() parks the VM thread in an un-preemptible native call, and
    # poll() reports true while the child is alive, so the kill must fire
    # on a live child only.
    sh.kill()
}
sh.wait()
sh.close()

print("test_pty_write_str_nul: all assertions passed")
