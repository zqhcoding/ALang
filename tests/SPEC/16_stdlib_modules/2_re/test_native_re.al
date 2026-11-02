#!al
import re
m = re.match("he", "hello")
assert(m != void)
assert(m.group() == "he")
m2 = re.search("(\\w+)@(\\w+)", "user@example")
assert(m2 != void)
assert(m2.group(1) == "user")
assert(m2.group(2) == "example")
result = re.sub("world", "earth", "hello world")
assert(result == "hello earth")
parts = re.split("\\s+", "a b   c")
assert(parts.len == 3)
