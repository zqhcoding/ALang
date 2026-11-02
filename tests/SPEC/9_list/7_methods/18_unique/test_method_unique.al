#!al

# SPEC 9.7.18: unique

lst = [1, 2, 2, 3, 1]
u = lst.unique()
assert(u.len == 3)
assert(u[0] == 1)
assert(u[1] == 2)
assert(u[2] == 3)

# Distinct types stay distinct (set-membership semantics, SPEC 10.1/11.1)
mixed = [1, 2, 2, "2", 1].unique()
assert(mixed.len == 3, "2 and \"2\" must not merge, got len " + str(mixed.len))
assert(mixed[0] == 1 && type(mixed[0]).name == "int", "first 1 stays int")
assert(mixed[1] == 2 && type(mixed[1]).name == "int", "2 stays int")
assert(mixed[2] == "2" && type(mixed[2]).name == "str", "string 2 stays str")
fl = [1, 1.0].unique()
assert(fl.len == 2, "1 and 1.0 must not merge, got len " + str(fl.len))

# Container elements are rejected like set.add
rejected = false
try {
    [[1], [1]].unique()
} catch e {
    rejected = e.message.contains("hashable")
}
assert(rejected, "container element must raise the guiding TypeError")

<: "PASS: §9.7.18 unique\n"
