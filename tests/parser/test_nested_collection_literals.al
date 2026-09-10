#!al
# Stage 3 parser: nested/mixed collection literal structures — the parser
# must build the full nested shape (list of list/dict/set, dict of list/dict).

mixed = [[1, [2]], {"a": [1, 2]}, {1, 2}]
assert(mixed.len == 3)
assert(mixed[0][1][0] == 2)
assert(mixed[1]["a"].len == 2)
assert(mixed[2].len == 2)

d = {"x": [1, {"y": 2}]}
assert(d["x"][1]["y"] == 2)

deep = [[[[42]]]]
assert(deep[0][0][0][0] == 42)

pairs = [[1, "one"], [2, "two"]]
assert(pairs[1][1] == "two")

empty_mix = [[], {}, set()]
assert(empty_mix[0].len == 0)
assert(empty_mix[1].len == 0)
assert(empty_mix[2].len == 0)

<: "nested collection literals PASS"
