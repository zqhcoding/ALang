#!al
import pty
import os

assert(type(pty).name == "object")

if os.uname()["sysname"] == "Windows" {
    argv = ["cmd.exe", "/c", "echo", "hello"]
} else {
    argv = ["/bin/sh", "-c", "echo hello"]
}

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

# poll() reports whether the child has exited. The one-shot `-c` child may
# exit before or after this check lands, so accept either value here; the
# deterministic `false` after wait()/close() is asserted below.
exited = p.poll()
assert(exited == true || exited == false)

code = p.wait()
assert(code == 0)

assert(p.wait() == -1)
assert(p.poll() == false)

p.close()
assert(p.poll() == false)
