#!al
# Guard: list.unique() deduplicates under the interpreter's == - the numeric
# promotion merges 1 and 1.0 (the first-seen spelling survives), cross-tag
# comparisons (2 vs "2") stay distinct, and object elements compare by
# identity. set.add keeps its type-distinct membership semantics; the two
# rules are documented separately now.

# numeric promotion merges int and float spellings
r = [3, 1, 2.0, 1.0, "a", 3.0].unique()
assert(r.len == 4, "1/1.0 and 3/3.0 merge, got " + str(r.len))
assert(r[0] == 3, "first spelling kept")
assert(r[1] == 1, "second element")
assert(r[2] == 2.0, "third element")
assert(r[3] == "a", "fourth element")
assert(type(r[1]).name == "int", "the first-seen spelling survives (int)")
assert(type(r[2]).name == "float", "the first-seen spelling survives (float)")

# reversed order keeps the float spelling first
r2 = [1.0, 1].unique()
assert(r2.len == 1, "1.0 and 1 merge in reverse order too")
assert(type(r2[0]).name == "float", "the float spelling came first")

# cross-tag comparisons stay independent
r3 = [2, "2"].unique()
assert(r3.len == 2, "2 and \"2\" do not merge")

# large ints vs floats follow the == promotion
r4 = [9007199254740993, 9007199254740992.0].unique()
assert(r4.len == 1, "the promoted == pair merges, got " + str(r4.len))

# object elements compare by identity
class Box {
    v = 0
}
b1 = Box()
b2 = Box()
r5 = [b1, b2, b1].unique()
assert(r5.len == 2, "distinct instances stay distinct, same instance merges")

# set.add keeps its type-distinct membership semantics
s = set()
s.add(1)
s.add(1.0)
assert(s.len == 2, "set membership stays type-distinct")

<: "unique-equality PASS"
