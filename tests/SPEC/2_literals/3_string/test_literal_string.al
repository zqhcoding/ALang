#!al

# §2.3: string literals

# Double-quoted strings
assert("hello" == "hello")
<: "PASS: double-quoted string\n"

# Single-quoted strings
assert('world' == 'world')
<: "PASS: single-quoted string\n"

# Different quote types are equivalent
assert('hello' == "hello")
<: "PASS: single and double quotes equivalent\n"

# Empty string
assert("" == "")
<: "PASS: empty string\n"

# Single character
assert("a" == "a")
assert('a' == "a")
<: "PASS: single character string\n"
