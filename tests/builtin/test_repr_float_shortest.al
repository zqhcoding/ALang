#!al
# repr float used a fixed-6-decimals trim that collapsed repr(1.0000001)
# to "1" and disagreed with str(); both now render the shortest
# round-tripping form (shared FloatToShortest).
assert(repr(1.0000001) == "1.0000001")
assert(str(1.0000001) == "1.0000001")
assert(repr(0.1 + 0.2) == "0.30000000000000004")
assert(repr(1.5) == "1.5")
assert(repr(2.0) == "2")
assert(repr(-0.001) == "-0.001")
assert(str(0.1 + 0.2) == repr(0.1 + 0.2))
# NaN / inf keep their names
assert(repr(float("nan")) == "nan")
assert(repr(float("inf")) == "inf")
<: "repr float shortest ok"
