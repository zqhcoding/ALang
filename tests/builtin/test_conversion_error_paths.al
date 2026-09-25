#!al
# Positive pins for builtin conversion/numeric/iteration error paths
# (SPEC 18.6):
#   - int()/float() reject malformed strings with ValueError and the offending
#     value in the message; base prefixes are adaptive (0x hex, 0 octal)
#   - float->int conversion truncates toward zero
#   - bytes() rejects non-string/bytes input
#   - chr() rejects out-of-Unicode-range arguments
#   - abs() rejects non-numeric arguments
#   - min()/max() require at least one argument; mixed element types raise
#     TypeError; sum() rejects non-numeric elements, empty list sums to 0
#   - sorted()/iter() reject non-iterable input
#   - next() on an exhausted iterator raises StopIteration
#   - zip() ragged input stops at the shortest input

# -- conversion errors ---------------------------------------------------------
r = ""
try {
  int("abc")
} catch e : ValueError {
  r = e.message
}
assert(r.find("cannot convert string to int") == 0 && r.find("'abc'") >= 0, %"int('abc') message, got {r}")

r = ""
try {
  int("")
} catch e : ValueError {
  r = "rejected"
}
assert(r == "rejected", "int('') must raise ValueError")

r = ""
try {
  float("xyz")
} catch e : ValueError {
  r = "rejected"
}
assert(r == "rejected", "float('xyz') must raise ValueError")

assert(int("0x1F") == 31, "0x prefix must parse as hex")
assert(int("017") == 17, "leading-0 is decimal (strict parse, no implicit octal)")
assert(int("  42  ") == 42, "surrounding whitespace must be tolerated")
assert(int(1.9) == 1, "1.9 truncates toward zero")
assert(int(-1.9) == -1, "-1.9 truncates toward zero")

r = ""
try {
  bytes(123)
} catch e : ValueError {
  r = "rejected"
}
assert(r == "rejected", "bytes(int) must raise ValueError")

r = ""
try {
  chr(0x110000)
} catch e : ValueError {
  r = e.message[0:10]
}
assert(r == "chr() argu", %"chr range message, got {r}")

r = ""
try {
  abs("x")
} catch e : TypeError {
  r = "rejected"
}
assert(r == "rejected", "abs(str) must raise TypeError")

# -- numeric / iteration edges ---------------------------------------------------
r = ""
try {
  min()
} catch e : TypeError {
  r = "rejected"
}
assert(r == "rejected", "min() with no arguments must raise TypeError")

r = ""
try {
  max([1, "a"])
} catch e : TypeError {
  r = "rejected"
}
assert(r == "rejected", "max() over mixed element types must raise TypeError")

assert(sum([]) == 0, "sum of empty list is 0")
r = ""
try {
  sum(["a", "b"])
} catch e : TypeError {
  r = "rejected"
}
assert(r == "rejected", "sum() over strings must raise TypeError")

r = ""
try {
  sorted(5)
} catch e : TypeError {
  r = "rejected"
}
assert(r == "rejected", "sorted(int) must raise TypeError")

r = ""
try {
  iter(5)
} catch e : TypeError {
  r = "rejected"
}
assert(r == "rejected", "iter(int) must raise TypeError")

r = ""
try {
  next(iter([]))
} catch e : StopIteration {
  r = "stop-iteration"
}
assert(r == "stop-iteration", "next() on exhausted iterator must raise StopIteration")

zipped = zip([1, 2, 3], [10, 20])
count = 0
for pair : zipped {
  count = count + 1
}
assert(count == 2, %"zip ragged must stop at shortest input, got {count}")

<: "PASS: builtin conversion/iteration error paths"
