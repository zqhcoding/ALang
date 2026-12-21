#!al
# SPEC 16.20: a seed fixes the thread's sequence; values stay in range.
import random

random.seed(42)
a = random.int(1, 100)
random.seed(42)
assert(random.int(1, 100) == a, "the same seed repeats the sequence")
v = random.float()
assert(v >= 0.0 && v < 1.0, "float in [0, 1)")
<: "PASS: random\n"
