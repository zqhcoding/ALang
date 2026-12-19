#!al
# Guard: attribute storage must answer the same object on every read path.
# A weakref holder stored in a PLAIN (non-weak-declared) attribute used to be
# unwrapped to its target by getattr/vars/native reads while the dot read
# returned the holder - two answers for one attribute, and after the target
# died the reflection paths reported void while the holder was still alive.
import time

class Box { w }
class Payload { tag }
p = Payload(0)
p.tag = 7
b = Box(0)
b.w = weakref(p)
holder = b.w
assert(str(type(holder)) == "weakref", "dot read must return the holder, got " + str(type(holder)))
assert(str(type(getattr(b, "w"))) == "weakref", "getattr must answer like the dot read, got "
    + str(type(getattr(b, "w"))))
assert(str(type(vars(b)["w"])) == "weakref", "vars must answer like the dot read")
p = void
time.sleep(0.05)
k = 0
while k < 5000 {
    t = {"x": k}
    k += 1
}
assert(holder.get() == void, "the target must be dead by now")
assert(getattr(b, "w") != void, "getattr reported void while the holder is alive")
assert(vars(b)["w"] != void, "vars reported void while the holder is alive")
println("PASS weak attr reflection parity")
