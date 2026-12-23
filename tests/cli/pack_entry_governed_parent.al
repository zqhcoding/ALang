#!al
# Governed parent fixture for the packed-entry guard: started under an
# enforcing capability policy, this run publishes its own inherited policy
# channel, so every interpreter it starts reads it as a locked baseline
# while a packed single-file app ignores the channel entirely. Prints the
# child's combined output for the driver to assert on.
import os
import sys

cmd = ""
for i : range(sys.argv.len) {
    if i == 0 {
        continue
    }
    if cmd != "" {
        cmd += " "
    }
    cmd += "\"" + sys.argv[i] + "\""
}
print(os.popen(cmd + " 2>&1"))
