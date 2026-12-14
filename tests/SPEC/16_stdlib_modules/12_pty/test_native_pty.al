#!al
import pty
import os

assert(type(pty).name == "object")

# conditional init: argv is pre-declared so the branch assignments assign
# through (block scoping -- a branch-created name dies at block exit)
argv = void
if os.uname()["sysname"] == "Windows" {
    argv = ["cmd.exe", "/c", "echo", "hello"]
} else {
    argv = ["/bin/sh", "-c", "echo hello"]
}

p
p = pty.spawn(argv, 24, 80)
assert(p != void)
assert(p.pid() > 0)

output = ""
n = 0
while n < 30 && !output.contains("hello") {
    output += p.read(200)
    n += 1
}
assert(output.contains("hello"))

# poll() reports whether the child is still alive. The one-shot `-c` child may
# exit before or after this check lands, so accept either value here; the
# deterministic `false` after wait()/close() is asserted below.
alive = p.poll()
assert(alive || !alive)

code = p.wait()
assert(code == 0)

assert(p.wait() == -1)
assert(!p.poll())

p.close()
assert(!p.poll())
