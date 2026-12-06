#!al
# eval/exec used to append a fresh code set to the VM on EVERY call and
# re-intern the whole module symbol table, so a loop over the same string
# grew the code pool without bound and slowed down quadratically. The
# compiled codes are resident once now and repeat calls reuse them.
import time

total = 0
for i : range(500) {
    total = total + eval("1 + 2")
}
assert(total == 1500)

# Distinct sources still each work and re-evaluate correctly
r1 = eval("x * y", {"x": 3, "y": 4})
assert(r1 == 12)
r2 = eval("x * y", {"x": 5, "y": 6})
assert(r2 == 30)

# The repeated-source loop stays fast (resident reuse): 500 calls complete
# well inside a generous wall-clock bound.
t0 = time.monotonicMs()
for i : range(500) {
    eval("1 + 2")
}
t1 = time.monotonicMs()
assert(t1 - t0 < 5000, "eval loop took " + str(t1 - t0) + "ms")
<: "eval reuse ok"
