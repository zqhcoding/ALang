#!al
# RegexObject.subn(replacement, text) -> [resultString, count] - the object
# form of re.subn. SPEC 12.3.1: re.compile returns a RegexObject holding the
# module-level counterparts, so .subn must exist beside .sub with the same
# substitution engine and the [str, int] return shape.
import re

r = re.compile("o")
r1 = r.subn("x", "hello world")
assert(r1[0] == "hellx wxrld", %"r1[0]={r1[0]}")
assert(r1[1] == 2, %"r1[1]={r1[1]}")

# No match: original text back, count 0.
r2 = r.subn("x", "hello world hello world")
assert(r2[0] == "hellx wxrld hellx wxrld", %"r2[0]={r2[0]}")
assert(r2[1] == 4, %"r2[1]={r2[1]}")

nm = re.compile("zzz").subn("x", "hello world")
assert(nm[0] == "hello world", %"nm[0]={nm[0]}")
assert(nm[1] == 0, %"nm[1]={nm[1]}")

# Group back-references work like .sub.
gb = re.compile("(\\w+)@(\\w+)").subn("$2.$1", "user@host")
assert(gb[0] == "host.user", %"gb[0]={gb[0]}")
assert(gb[1] == 1, %"gb[1]={gb[1]}")

# Flags are preserved from the compiled pattern.
ci = re.compile("hello", re.I).subn("hi", "HELLO world")
assert(ci[0] == "hi world", %"ci[0]={ci[0]}")
assert(ci[1] == 1, %"ci[1]={ci[1]}")

# Same result as the module-level form.
ns = re.subn("o", "x", "hello world")
ob = r.subn("x", "hello world")
assert(ob[0] == ns[0] && ob[1] == ns[1], %"ob={ob} ns={ns}")

print("regex object subn OK")
