#!al
# Guard: the 1-argument range loop specialization must match the documented
# range() semantics (SPEC 5.2.3: range materializes an int list immediately)
# and the observable behavior of the 2-argument form.
#
# Today the 1-arg lowering re-evaluates the bound expression every iteration
# and stores the increment into the element slot itself, so:
#   - mutating the bound variable inside the body extends the loop (live
#     bound) while the 2-arg form iterates a snapshot;
#   - assigning to the loop element truncates the iteration.
# Desired: both forms iterate a materialized sequence; element writes do not
# affect iteration. See reviews/issues/ for the matching entry.

# Case 1: bound must behave as a snapshot (like the 2-arg form below)
n = 3
cnt = 0
for i : range(n) {
    cnt += 1
    n += 1
    assert(cnt <= 3, "1-arg range bound is re-evaluated per iteration (live bound)")
}
assert(cnt == 3, "1-arg range must iterate the snapshot bound, got " + str(cnt))

# Control: the 2-arg form materializes (correct today)
m = 3
c2 = 0
for j : range(0, m) {
    c2 += 1
    m += 1
}
assert(c2 == 3, "2-arg range must iterate the materialized list, got " + str(c2))

# Case 2: element writes must not affect the iteration count
steps = 0
for i : range(5) {
    steps += 1
    i = 100
    assert(steps <= 5, "element write corrupted the loop counter")
}
assert(steps == 5, "element write must not truncate the loop, got " + str(steps))

<: "PASS: range single-form semantics"
