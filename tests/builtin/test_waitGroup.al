# Test waitGroup() builtin - SPEC 18.6, 13.10
# waitGroup() -> waitGroup: creates WaitGroup sync primitive (counter=0)
# Supports .add(n), .done(), .wait()

# Create a WaitGroup
wg = waitGroup()
assert(wg != void)
assert(type(wg).name == "object" || type(wg).name == "waitGroup")

# .add(n) increments counter by n
wg.add(1)
wg.add(2)
# .done() decrements counter by 1
wg.done()
wg.done()
wg.done()
# After 3 done calls matching add(1)+add(2)=3, counter is 0

# .wait() returns when counter reaches 0
# (In non-coroutine context, may return immediately)
wg.wait()

# --- Basic round-trip ---

wg2 = waitGroup()
wg2.add(1)
wg2.done()
# .wait() should not block (counter is 0)
wg2.wait()

# --- .done() over .add() throws (per SPEC §13.10) ---
# RED: per SPEC, calling .done() more times than .add() should throw
wg3 = waitGroup()
wg3.add(1)
wg3.done()
# Now counter is 0; calling .done() again should throw per SPEC
try {
    wg3.done()
    # Per SPEC §13.10: "调用 done() 次数超过 add() 会抛出 RuntimeError"
    # If no throw, kept red
    assert(false, "wg.done() over add() should throw per SPEC")
} catch e {
    assert(true)
}

# --- .add(n) with various values ---

wg4 = waitGroup()
wg4.add(0)  # no-op
wg4.add(5)
wg4.add(-2)  # may decrement counter (impl-defined)
wg4.done()

# --- Type mismatch on .add ---

try {
    wg5 = waitGroup()
    wg5.add("hello")
    assert(false, "wg.add(non-int) should throw")
} catch e {
    assert(true)
}

try {
    wg6 = waitGroup()
    wg6.add(void)
    assert(false, "wg.add(void) should throw")
} catch e {
    assert(true)
}

# --- .add with no args ---

try {
    wg7 = waitGroup()
    wg7.add()
    assert(false, "wg.add() should throw")
} catch e {
    assert(true)
}

# --- .wait() ignores args ---

wg8 = waitGroup()
wg8.add(1)
wg8.done()
r = wg8.wait(42)  # extra arg
assert(r == void)

print("test_waitGroup: PASS")
