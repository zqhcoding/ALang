#!al
# SPEC 8.1.2: try/finally
fin1 = false
try { } finally { fin1 = true }
assert(fin1)

fin2 = false
caught = false
try { throw "err" } catch e { caught = true } finally { fin2 = true }
assert(caught && fin2)

fin3 = false
try { try { throw "inner" } finally { fin3 = true } } catch e { }
assert(fin3)

<: "PASS: §8.1.2 try/finally\n"
