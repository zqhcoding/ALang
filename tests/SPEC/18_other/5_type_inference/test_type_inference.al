#!al
# §18.5: compile-time type inference and validation
x : int = 5
assert(x == 5)

x2 : list[*] = [1, "hello"]
assert(x2.len == 2)

x3 : void = 5
assert(x3 == 5)

x4 : float = 3.14
assert(x4 == 3.14)

x5 : bool = true
assert(x5 == true)

<: "PASS: §18.5 type inference\n"
