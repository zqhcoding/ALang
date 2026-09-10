#!al
# Stage 4 positive: runtime return-type checking accepts correct values
# across the annotation family (SPEC §3.3.5).

# void annotation = no constraint: may return a value or nothing
function AnyValue() : void {
  return 42
}
assert(AnyValue() == 42)

function Nothing() : void {
  return
}
Nothing()

# int / float / bool / str
function I() : int { return 1 }
function F() : float { return 1.5 }
function B() : bool { return true }
function S() : str { return "s" }
assert(I() == 1 && F() == 1.5 && B() && S() == "s")

# bytes (return path is wired — GetSlotTypeFromName has SlotBytes)
function By() : bytes { return b"xy" }
assert(By().len == 2)

# string alias on the return path (owner ruling D)
function Alias() : string { return "a" }
assert(Alias() == "a")

# strictness: float annotation rejects an int return at RUNTIME too
# (pinned negatively in test_ret_mismatch.al family)

<: "return type ok PASS"
