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

# typed >: targets: a basic type annotation drives the parse (queue-fed
# lines exercise the coroutine queue path)
feedInput("3\n")
h : float = 0.0
>: h
assert(type(h).name == "float" && h == 3.0, "annotated float target parses a dot-less line, got " + str(h))

feedInput("3.5\n")
k : int = 0
caught = false
try {
    >: k
} catch e : ValueError {
    caught = true
}
assert(caught, "a dotted line into an int target raises ValueError")

feedInput("\n")
s2 : str = "x"
>: s2
assert(s2 == "", "a blank line reads as the empty str for an annotated target, got " + str(s2))

<: "PASS: input operator\n"
