#!al
# Guard: `x = = 5` (double assign) — malformed but lexable; must be a clean
# parse error, never a crash.
x = = 5
<: "unreachable"
