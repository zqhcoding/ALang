feedInput("42")
x : int
>: x
assert(x == 42)

# input() auto-infers type per SPEC 15.2: has . -> float
feedInput("3.14")
y = input()
assert(type(y).name == "float")
assert(y == 3.14)

feedInput("hello world")
s = input()
assert(s == "hello world")

# input(prompt) prints prompt then reads
feedInput("prompted\n")
r = input("enter: ")
assert(r == "prompted")

<: "PASS: §4.8.2 input operator\n"
