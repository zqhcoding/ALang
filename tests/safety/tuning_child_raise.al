#!al
# Child fixture: the narrow-only rule for capability.setQuota -- raising or
# repeating a ceiling throws ValueError, unknown kinds throw ValueError, and
# the read-back getter reflects the applied ceiling.
import capability

# 1. Lower from unlimited: any positive ceiling applies.
assert(capability.setQuota("heap", 4194304) == void, "first lowering applies")
assert(capability.quota("heap") == 4194304, "getter reflects the ceiling")

# 2. Raising is rejected.
try {
  capability.setQuota("heap", 8388608)
  assert(false, "raising the ceiling must throw")
} catch e : ValueError {
}

# 3. Repeating the current ceiling is rejected (strictly-lower rule).
try {
  capability.setQuota("heap", 4194304)
  assert(false, "repeating the ceiling must throw")
} catch e : ValueError {
}

# 4. Further lowering still applies.
assert(capability.setQuota("heap", 1048576) == void, "further lowering applies")
assert(capability.quota("heap") == 1048576, "getter reflects the lower ceiling")

# 5. Unknown kinds are rejected with guidance.
for bad : ["bogus", "time", "heapBytes"] {
  try {
    capability.setQuota(bad, 100)
    assert(false, %"unknown quota '{bad}' must throw")
  } catch e : ValueError {
  }
}

# 6. Non-positive ceilings are rejected (unlimited is the default, never a
# value this call accepts; the ceiling can only be lowered).
try {
  capability.setQuota("heap", 0)
  assert(false, "a zero ceiling must throw")
} catch e : ValueError {
}

print("OK-RAISE-REJECTED")
