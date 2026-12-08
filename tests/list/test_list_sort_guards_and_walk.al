#!al
# Guard: list.sort() rejects every argument form (the order is fixed by the
# builtin ranking, so no comparator/key/reverse form exists), removing the
# element under the walk cursor inside a for-in over the same list is bounded
# and leaves a deterministic result (the walk bound is frozen at loop entry
# and each step re-checks the live length, so a removal shifts followers left
# and the cursor skips the shifted element instead of crashing), iter() walks
# obey the same contract, list * int raises for positive and negative counts,
# list + scalar appends into a new list, and += concatenates in place for a
# list right-hand side (appends it as one element for a scalar) without
# disturbing any aliased binding.

# Arm 1: sort() argument rejection family.
raised = false
try {
    [3, 1, 2].sort(true)
} catch e : TypeError {
    raised = true
}
assert(raised, "list.sort(bool) must raise TypeError")

raised = false
try {
    [3, 1, 2].sort(function(a) { return a })
} catch e : TypeError {
    raised = true
}
assert(raised, "list.sort(keyFn) must raise TypeError")

raised = false
try {
    [3, 1, 2].sort(function(a, b) { return a - b }, true)
} catch e : TypeError {
    raised = true
}
assert(raised, "list.sort(cmp, reverse) must raise TypeError")

# Arm 2: remove-under-cursor inside a for-in over the same list.
lst = [1, 2, 3, 4, 5]
visited = []
for x : lst {
    visited.append(x)
    if x == 2 {
        lst.remove(x)
    }
}
assert(str(visited) == "[1, 2, 4, 5]", "walk must visit 1,2, then the shifted 4,5; got: " + str(visited))
assert(str(lst) == "[1, 3, 4, 5]", "removal must leave [1, 3, 4, 5]; got: " + str(lst))

# Arm 3: the iter() path obeys the same removal contract.
lst2 = [1, 2, 3, 4]
it = iter(lst2)
seen = []
for x : it {
    seen.append(x)
    if x == 1 {
        lst2.remove(2)
    }
}
assert(str(seen) == "[1, 3, 4]", "iter() walk must not revisit or crash after removal; got: " + str(seen))
assert(str(lst2) == "[1, 3, 4]", "iter() walk final content; got: " + str(lst2))

# Arm 4: list * int is rejected for both signs.
raised = false
try {
    [1, 2] * 3
} catch e : TypeError {
    raised = true
}
assert(raised, "list * positive int must raise TypeError")

raised = false
try {
    [1, 2] * -1
} catch e : TypeError {
    raised = true
}
assert(raised, "list * negative int must raise TypeError")

# Arm 5: list + scalar appends into a new list.
a = [1, 2]
b = a + 3
assert(str(a) == "[1, 2]", "the left operand must stay untouched")
assert(str(b) == "[1, 2, 3]", "list + scalar must append into a new list; got: " + str(b))

# Arm 6: += appends the right-hand value itself as one element, so
# self-append builds a self-referential list instead of duplicating.
# Arm 6: += with a list right-hand side concatenates in place, and the
# augmented form must not disturb aliased slots: self-concat duplicates the
# elements, and extending one binding leaves the other binding that aliases
# the same list untouched.
c = [1, 2]
c += c
assert(str(c) == "[1, 2, 1, 2]", "list += itself must duplicate the elements; got: " + str(c))
d = [1, 2]
e = d
d += [3, 4]
assert(str(d) == "[1, 2, 3, 4]", "the extended binding must hold the concat result; got: " + str(d))
assert(str(e) == "[1, 2]", "the aliased binding must survive the augmented add; got: " + str(e))
f = [5, 6]
f += f
assert(str(f) == "[5, 6, 5, 6]", "self-concat in a fresh binding must duplicate; got: " + str(f))

<: "test_list_sort_guards_and_walk: PASS"
