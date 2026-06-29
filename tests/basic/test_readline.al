#!al
# Test readLine() intrinsic
# Uses feedInput to provide data — readLine blocks waiting for stdin input

feedInput("hello world\n")
s = readLine()
assert(s == "hello world\n")
assert(s.len == 12)

feedInput("\n")
s2 = readLine()
assert(s2 == "\n")
assert(s2.len == 1)

<: "readLine test passed!\n"
