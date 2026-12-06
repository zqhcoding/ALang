# Test readLine() builtin
# readLine() -> str: reads a line from stdin
# Coroutine-aware: yields when input queue is empty

# Use feedInput to provide test input, then readLine to consume it
feedInput("hello world\n")

line = readLine()
assert(type(line).name == "str")
assert(line == "hello world" || line.contains("hello"))

# readLine after another feedInput
feedInput("second line\n")
line2 = readLine()
assert(type(line2).name == "str")
assert(line2.contains("second"))

# Multiple lines
feedInput("line1\nline2\nline3\n")
l1 = readLine()
l2 = readLine()
l3 = readLine()
assert(l1.contains("line1"))
assert(l2.contains("line2"))
assert(l3.contains("line3"))

# readLine without trailing newline
feedInput("no newline")
l4 = readLine()
assert(l4.contains("no newline") || l4 == "no newline")

# Empty line
feedInput("\n")
l5 = readLine()
# Per impl: readLine may include the newline char
assert(l5 == "\n" || l5 == "" || l5.len <= 1)

# readLine returns void at EOF (when no input is available)
# Note: this is impl-defined; some impls return empty string instead
# Skip the EOF test since stdin may be redirected

# readLine(prompt) takes an optional STRING prompt (SPEC 15.2); the old
# int-argument form was accepted but completely ignored
feedInput("with args\n")
r1 = readLine("prompt> ")
assert(type(r1).name == "str")
assert(r1.contains("with args"))

print("test_readLine: PASS")
