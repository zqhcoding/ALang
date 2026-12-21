#!al
# Guard: a basic type annotation on the target drives >: parsing. An
# annotated target parses the line as its type (a dot-less line into a float
# target is a float - the old behavior silently stored an int), numeric and
# bool targets require the whole line to be one literal of that type and a
# mismatching line raises a catchable ValueError, a str target takes the raw
# line verbatim, and an unannotated target keeps the content-inferred
# behavior. A blank line is an ordinary line for annotated targets and keeps
# reading as end of input for unannotated ones.

# annotated float target: a dot-less line still parses as float
height : float = 0.0
>: height
assert(height == 3.0 && type(height).name == "float", "annotated float target parses a dot-less line as float, got " + str(height))

# annotated int target, plain and with surrounding whitespace
count : int = 0
>: count
assert(count == 42 && type(count).name == "int", "annotated int target parses an int")
padded : int = 0
>: padded
assert(padded == 42, "surrounding whitespace around an int literal is tolerated, got " + str(padded))

# annotated str target: the raw line, quotes included
name : str = ""
>: name
assert(name == "hello world", "annotated str target takes the raw line, got " + str(name))
quoted : str = ""
>: quoted
assert(quoted == "\"picked\"", "annotated str target keeps quotes verbatim, got " + str(quoted))

# annotated bool target
flag : bool = false
>: flag
assert(flag == true && type(flag).name == "bool", "annotated bool target parses a bool")
flip : bool = true
>: flip
assert(flip == false, "annotated bool target parses false")

# blank line: an annotated str target reads the empty string
blank : str = "x"
>: blank
assert(blank == "" && type(blank).name == "str", "a blank line reads as the empty str for an annotated target, got " + str(blank))

# mismatch lines raise a catchable ValueError naming the annotated type
badInt : int = 0
caught = false
try {
    >: badInt
} catch e : ValueError {
    caught = true
}
assert(caught, "a dotted line into an int target raises ValueError")

badInt2 : int = 0
caught = false
try {
    >: badInt2
} catch e : ValueError {
    caught = true
}
assert(caught, "trailing garbage after an int literal raises ValueError")

badFloat : float = 0.0
caught = false
try {
    >: badFloat
} catch e : ValueError {
    caught = true
}
assert(caught, "trailing garbage after a float literal raises ValueError")

badBool : bool = false
caught = false
try {
    >: badBool
} catch e : ValueError {
    caught = true
}
assert(caught, "a non-bool line into a bool target raises ValueError")

# unannotated targets keep the documented content-inferred behavior
mixed = 0
>: mixed
assert(mixed == 7 && type(mixed).name == "int", "unannotated keeps content inference")

mixed2 = 0.0
>: mixed2
assert(type(mixed2).name == "float" && mixed2 == 1.5, "a dotted line still infers float")

# a blank line into an unannotated target still reads as end of input
mixed3 = 0
caught = false
try {
    >: mixed3
} catch e : EOFError {
    caught = true
}
assert(caught, "a blank line into an unannotated target keeps raising EOFError")

<: "input-typed PASS"
