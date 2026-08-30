# Integration test: setRawMode + readRaw + feedInput
# Verifies that raw mode does not interfere with the feedInput internal queue,
# and that readRaw reads raw bytes correctly when raw mode is toggled.

# ── 1. readRaw without raw mode (feedInput provides bytes) ──
feedInput("hello")
r = readRaw(5)
assert(type(r).name == "str")
assert(r == "hello")

# ── 2. readRaw with raw mode ON (feedInput still works) ──
setRawMode(true)
feedInput("world")
r2 = readRaw(5)
setRawMode(false)
assert(r2 == "world")

# ── 3. readRaw partial then more ──
setRawMode(true)
feedInput("abcdef")
a = readRaw(3)
b = readRaw(3)
setRawMode(false)
assert(a == "abc")
assert(b == "def")

# ── 4. readRaw(1) — single byte ──
setRawMode(true)
feedInput("X")
c = readRaw(1)
setRawMode(false)
assert(c == "X")

# ── 5. readRaw(0) — empty or void (impl-defined) ──
setRawMode(true)
feedInput("Y")
d = readRaw(0)
setRawMode(false)
assert(type(d).name == "str" || d == void)

# ── 6. Toggle raw mode between readRaw calls ──
feedInput("P")
feedInput("Q")
setRawMode(true)
p = readRaw(1)
setRawMode(false)
setRawMode(true)
q = readRaw(1)
setRawMode(false)
assert(p == "P")
assert(q == "Q")

# ── 7. readRaw negative — impl-defined (max(1, n) = 1) ──
# feedInput provides data so readRaw(-1) doesn't block on stdin.
feedInput("Z")
setRawMode(true)
r = readRaw(-1)
setRawMode(false)
assert(type(r).name == "str" || r == void)

# ── 8. readRaw with EOF sentinel (feedInput("") pushes EOF) ──
# Without feedInput, readRaw blocks on stdin. feedInput("") pushes an
# empty-string EOF sentinel so readRaw returns void without blocking.
setRawMode(true)
feedInput("")
r = readRaw(1)
setRawMode(false)
assert(r == void)

print("test_setRawMode_readRaw_integration: PASS")
