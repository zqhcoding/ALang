#!al
# SPEC §18.6: readLine() reads a line from stdin (always returns string)
# Coroutine-aware: yields when input queue is empty

# feedInput + readLine round-trip
feedInput("hello world\n")
line = readLine()
assert(type(line).name == "str")
assert(line.contains("hello world"))

# Multiple lines
feedInput("line1\nline2\nline3\n")
l1 = readLine()
l2 = readLine()
l3 = readLine()
assert(l1.contains("line1"))
assert(l2.contains("line2"))
assert(l3.contains("line3"))

# Empty line
feedInput("\n")
empty = readLine()
assert(type(empty).name == "str")

# readLine returns string type always (when input is available)
feedInput("type_check\n")
r_typed = readLine()
assert(type(r_typed).name == "str")

# Type mismatch: readLine ignores args
feedInput("with_args\n")
r = readLine(42)
assert(type(r).name == "str")
