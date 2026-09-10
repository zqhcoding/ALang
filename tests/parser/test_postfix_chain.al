#!al
# Stage 3 parser: postfix chains — attribute / call / subscript suffixes
# stack arbitrarily on any receiver. Regression family for the stage-1
# literal-receiver fixes (ParseCallAndAttribute unification).

# string receivers
s = "hello world"
assert(s.split(" ")[1] == "world")
assert(s.split(" ").len == 2)
assert("abc".upper().len == 3)
assert("abc".len == 3)

# array receivers, chained subscripts
arr = [[1, 2], [3, 4]]
assert(arr[1][0] == 3)
assert(arr[0].len == 2)
assert([9, 8][1] == 8)

# parenthesized expression receiver (string result)
assert(("a" + "b" + "c").upper() == "ABC")

# dict value then method then subscript
d = {"k": [10, 20, 30]}
assert(d["k"].len == 3)
assert(d["k"][2] == 30)

# long mixed chain
m = [[1, 2, 3]]
assert(m[0].toString().len > 0)
assert(m[0].slice(1, 3)[0] == 2)

<: "postfix chain PASS"
