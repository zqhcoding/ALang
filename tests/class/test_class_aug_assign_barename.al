# Test: bare-name augmented assignment (+=, -=) inside class methods.
# Without the CompileAugAssign fix, the read path reads this.x correctly
# via scope chain resolution, but the store path emits StoreLocal instead
# of StoreAttr, so this.x never changes.

class Counter {
    count = 0

    method Add(n) {
        count += n
    }

    method Sub(n) {
        count -= n
    }

    method Mul(n) {
        count *= n
    }

    method Get() {
        return count
    }
}

c = Counter()

c.Add(5)
assert(c.Get() == 5, "after Add(5) count should be 5, got " + str(c.Get()))

c.Add(3)
assert(c.Get() == 8, "after Add(3) count should be 8, got " + str(c.Get()))

c.Sub(2)
assert(c.Get() == 6, "after Sub(2) count should be 6, got " + str(c.Get()))

c.Mul(3)
assert(c.Get() == 18, "after Mul(3) count should be 18, got " + str(c.Get()))

<: "PASS: class augmented assignment with bare name works"
