#!al
# Guard: sys.coroId and sys.tid are documented module functions (they were
# registered but absent from the SPEC function table). coroId is the current
# coroutine's scheduling id (0 outside a coroutine context); tid is the OS
# thread id. Both return ints.
import sys

assert(type(sys.coroId()).name == "int", "coroId returns int")
assert(type(sys.tid()).name == "int", "tid returns int")
assert(sys.coroId() >= 0, "coroId is non-negative")
assert(sys.tid() > 0, "tid is a real thread id")

# a spawned coroutine reports its own scheduling id, distinct from the main's
seen = 0
function Probe() {
    extern seen
    seen = sys.coroId()
}
c = co Probe()
c.wait()
main = sys.coroId()
assert(main == 1, "the main coroutine's scheduling id is 1, got " + str(main))
assert(seen > 1, "a spawned coroutine gets a later scheduling id, got " + str(seen))

<: "sys-ids PASS"
