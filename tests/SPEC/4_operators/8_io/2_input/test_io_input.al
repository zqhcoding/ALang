feedInput("42")
x : int
>: x
assert(x == 42)

# input() returns str (mainstream contract); parsing is explicit
feedInput("3.14")
y = input()
assert(type(y).name == "str")
assert(float(y) == 3.14)

feedInput("hello world")
s = input()
assert(s == "hello world")

# input(prompt) prints prompt then reads
feedInput("prompted\n")
r = input("enter: ")
assert(r == "prompted")

<: "PASS: input operator\n"
