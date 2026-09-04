# Test Regex (compiled) object methods - SPEC 12.3.1
import re

# --- compile ---

# Basic compile
r = re.compile("hello")
assert(r != void)

# Compile with flags
ri = re.compile("hello", re.I)
assert(ri != void)

# Compile with capturing groups
rg = re.compile("(\\w+)@(\\w+)")
assert(rg != void)

# --- compiled search ---

s1 = r.search("hello world")
assert(s1 != void)
assert(s1.group() == "hello")

# Compiled search with no match
s2 = r.search("goodbye")
assert(s2 == void)

# --- compiled match ---

m1 = r.match("hello world")
assert(m1 != void)
assert(m1.group() == "hello")

m2 = r.match("goodbye")
assert(m2 == void)

# --- compiled fullMatch ---

fm1 = r.fullMatch("hello")
assert(fm1 != void)
assert(fm1.group() == "hello")

fm2 = r.fullMatch("hello world")
assert(fm2 == void)

# --- compiled findAll ---

fa1 = r.findAll("hello hello hello")
assert(fa1.len == 3)
assert(fa1[0] == "hello")

fa2 = r.findAll("goodbye")
assert(fa2.len == 0)

# findAll with capturing groups returns nested lists
fa3 = rg.findAll("user@example admin@test")
assert(fa3.len == 2)

# --- compiled findIter (lazy iterator: for-in, no .len/indexing) ---

fi1 = r.findIter("hello world hello")
assert(type(fi1).name == "iterator")
fi1Count = 0
fi1First = ""
for m : fi1 {
  if fi1Count == 0 {
    fi1First = m.group()
  }
  fi1Count += 1
}
assert(fi1Count == 2)
assert(fi1First == "hello")

# --- compiled sub ---

sub1 = r.sub("hi", "hello world")
assert(sub1 == "hi world")

sub2 = r.sub("hi", "goodbye")  # no match
assert(sub2 == "goodbye")

# Compiled sub with backreference
# Pattern (\w+)@(\w+) matches "user@example" entirely.
# Replacement "[$1]" expands $1 = "user", so the whole match becomes "[user]".
sub3 = rg.sub("[$1]", "user@example")
assert(sub3 == "[user]")

# --- compiled split ---

sp1 = r.split("a hello b hello c")
assert(type(sp1).name == "list")
assert(sp1.len >= 3)

# --- flags preserved in compiled object ---

# Case-insensitive compiled regex matches uppercase
m_ci = ri.match("HELLO")
assert(m_ci != void)
assert(m_ci.group() == "HELLO")

# Verify flag is applied to all methods
s_ci = ri.search("Say HELLO here")
assert(s_ci != void)
assert(s_ci.group() == "HELLO")

fa_ci = ri.findAll("Hello HELLO hello")
assert(fa_ci.len == 3)

# --- reuse compiled regex multiple times ---

r2 = re.compile("\\d+")
results = []
for text : ["abc123", "xyz789", "no digits", "42"] {
    m = r2.search(text)
    if m != void {
        results.append(m.group())
    }
}
assert(results.len == 3)
assert(results[0] == "123")
assert(results[1] == "789")
assert(results[2] == "42")

print("test_re_regex_obj: PASS")
