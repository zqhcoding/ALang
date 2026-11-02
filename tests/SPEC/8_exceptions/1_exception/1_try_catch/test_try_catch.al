#!al
# SPEC 8.1.1: try/catch basic syntax
ok = false
try { throw "error" } catch e { assert(e == "error") }

ok2 = false
try { throw 42 } catch { ok2 = true }
assert(ok2)

ok3 = false
try { throw "str" } catch e : str { ok3 = true } catch e { }
assert(ok3)

ok4 = false
try { x = 10 / 0 } catch e { ok4 = true }
assert(ok4)

ok5 = false
try { throw false } catch e { ok5 = true }
assert(ok5)

<: "PASS: §8.1.1 try/catch\n"
