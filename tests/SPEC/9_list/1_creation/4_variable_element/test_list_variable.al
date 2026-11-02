#!al

# SPEC 9.1.4: Variable elements

a = 10
b = 20
lst = [a, b, a + b]
assert(lst[2] == 30)
<: "PASS: §9.1.4 variable element list\n"
