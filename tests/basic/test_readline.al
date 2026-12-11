#!al
# Test readLine() intrinsic
# Uses feedInput to provide data — readLine blocks waiting for stdin input

feedInput("hello world\n")
s = readLine()
assert(s == "hello world")
assert(s.len == 11)

feedInput("\n")
s2 = readLine()
assert(s2 == "")
assert(s2.len == 0)

<: "readLine test passed!\n"
