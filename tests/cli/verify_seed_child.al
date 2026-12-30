#!al
# Seed probe: writes three math.random values and three random.int values.
# argv: <output path> <mode>; mode math-reseed applies math.seed(1) first,
# random-reseed applies random.seed(1) first.
import fs
import math
import random
import sys

mode = sys.argv[2]
if mode == "math-reseed" {
    math.seed(1)
}
if mode == "random-reseed" {
    random.seed(1)
}
vals = []
for i : range(3) {
    vals.append(str(math.random()))
}
for i : range(3) {
    vals.append(str(random.int(1, 1000)))
}
fs.writeFile(sys.argv[1], vals.join(","))
