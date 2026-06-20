feedInput("42")
x : int
>: x
assert(x == 42)

feedInput("3.14")
y = input()
assert(y == 3.14)

feedInput("\"hello\"")
s = input()
assert(s == "hello")

<: "PASS: §4.8.2 input operator\n"
