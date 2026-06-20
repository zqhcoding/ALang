#!al
import math
assert(math.fabs(-5) == 5.0)
assert(math.sqrt(16) == 4.0)
assert(math.PI > 3.14)
assert(math.E > 2.71)
assert(math.ceil(3.2) == 4.0)
assert(math.floor(3.8) == 3.0)
assert(math.pow(2, 10) == 1024.0)
assert(math.min(3, 7) == 3.0)
assert(math.max(3, 7) == 7.0)
r = math.random()
assert(r >= 0.0 && r < 1.0)
