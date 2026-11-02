#!al

# SPEC 10.4: String comparison

str1 = "hello"
str2 = "hello"
str3 = "world"

# Equality
assert(str1 == str2)
assert(str1 != str3)

# Lexicographic ordering
assert("a" < "b")
assert("a" <= "b")
assert("b" > "a")
assert("b" >= "a")
assert("abc" != "xyz")

# Empty string comparisons
assert("" < "a")
assert("" != "a")
assert("" == "")

<: "PASS: §10.4 string compare\n"
