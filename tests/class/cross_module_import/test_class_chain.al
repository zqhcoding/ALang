# Test: method chaining on cross-module class instances

import chain_mod

# Direct module: chain method calls
b1 = chain_mod.Builder()
b1.Add(10).Add(20).Mul(2)
assert(b1.Get() == 60, "chained Add+Add+Mul via direct module")

# Symbol import + chain
import chain_mod.Builder
b2 = Builder()
b2.Add(5).Mul(3).Add(1)
assert(b2.Get() == 16, "chained Add+Mul+Add via symbol import")

# Chaining from a single expression
b3 = chain_mod.Builder()
b3.Add(1).Add(2).Add(3).Add(4)
assert(b3.Get() == 10, "four-deep chain via direct module")

<: "All class method chaining tests passed\n"
