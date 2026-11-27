#!al
# Audit-side GC test: dict entries mixing interned-string keys, unique-string
# values, and object values must survive aggressive GC. Interned keys use
# borrowed references (kTagInternedString, no GcRef) and rely on the pool;
# unique values use GcRef. Sweep must keep both alive via marking + the
# string keep-alive/DecRefChildStrings rules.

function MakeEntry(n) {
  d = {}
  d["key-" + str(n)] = "val-" + str(n)
  class Box {
    num = 0
  }
  b = Box()
  b.num = n
  d["obj"] = b
  return d
}

function Churn(n) {
  junk = []
  for i : range(n) {
    junk.append({})
  }
}

# Build a table of entries that escapes the builder function.
table = []
i = 0
while i < 500 {
  table.append(MakeEntry(i))
  Churn(20)
  i = i + 1
}

# Verify every entry is intact after all the GC churn.
j = 0
while j < 500 {
  d = table[j]
  if !(d["key-" + str(j)] == "val-" + str(j)) {
    <: "FAIL: unique-string value lost at " + str(j) + "\n"
    exit(1)
  }
  if !(d["obj"].num == j) {
    <: "FAIL: object value lost at " + str(j) + "\n"
    exit(1)
  }
  j = j + 1
}

<: "PASS: interned keys + unique string/object values survive GC (" + str(i) + " entries)\n"
exit(0)