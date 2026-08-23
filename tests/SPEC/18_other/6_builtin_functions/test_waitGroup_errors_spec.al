#!al
# SPEC §13.10: waitGroup() errors
# .done() called more times than .add() throws RuntimeError

wg = waitGroup()
assert(wg != void)

# Basic round-trip works
wg.add(1)
wg.done()
wg.wait()

# .done() over .add() should throw per SPEC §13.10
wg2 = waitGroup()
wg2.add(1)
wg2.done()
# Now counter is 0; calling .done() again should throw
try {
    wg2.done()
    assert(false, "wg.done() over add() should throw per SPEC §13.10")
} catch e {
    assert(true)
}

# Type mismatch on .add
wg3 = waitGroup()
try {
    wg3.add("hello")
    assert(false, "wg.add(non-int) should throw")
} catch e {
    assert(true)
}

try {
    wg3.add(void)
    assert(false, "wg.add(void) should throw")
} catch e {
    assert(true)
}

try {
    wg3.add()
    assert(false, "wg.add() should throw")
} catch e {
    assert(true)
}
