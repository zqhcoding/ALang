#!al
# SPEC 6.2.3: containers are passed by reference -- in-place modifications
# inside the function are visible to the caller; re-assigning the parameter
# only rebinds the local name. Scalars are passed by value.
function AppendTo(xs) {
    xs.append(4)
    return xs
}
nums = [1, 2, 3]
AppendTo(nums)
assert(nums.len == 4, "in-place append visible to caller: " + str(nums.len))
assert(nums[3] == 4, "appended element present")

function Reassign(xs) {
    xs = [9]
    return xs
}
kept = [1, 2]
Reassign(kept)
assert(kept.len == 2, "parameter reassignment does not affect caller")

function ModifyDict(d) {
    d["added"] = true
}
box = {}
ModifyDict(box)
assert(box["added"] == true, "dict in-place write visible to caller")

scalar = 5
function Bump(x) {
    x = x + 10
    return x
}
assert(Bump(scalar) == 15, "scalar return value")
assert(scalar == 5, "scalar remains unchanged (by value)")
<: "PASS: 6.2.3 container params are by-reference"
