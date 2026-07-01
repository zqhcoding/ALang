#!al
import pty
assert(type(pty).name == "object")

p = pty.open(["echo", "hello"], 24, 80)
assert(p != void)
assert(p.pid() > 0)
assert(p.fd() >= 3)

output = p.read(3000)
assert(output != "")
assert(output.contains("hello"))

alive = p.poll()
assert(alive == true || alive == false)

p.close()
assert(p.poll() == false)
