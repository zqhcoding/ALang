#!al
# Audit-side GC test: heavy string construction under aggressive GC.
# Repeated concatenation grows the unique-string slab; += reassigns Slots
# (RC churn); join() builds one string from many. Sweep must not free a
# unique string that is still referenced (keep-alive rule + DecRefChildStrings).

function Churn(n) {
  junk = []
  for i : range(n) {
    junk.append({})
  }
}

# 1. Incremental += building (many intermediate strings, RC churn)
function BuildByPlus(n) {
  s = ""
  for i : range(n) {
    s = s + str(i)
  }
  return s
}

# 2. join() from a large element list
function BuildByJoin(n) {
  parts = []
  for i : range(n) {
    parts.append("p" + str(i))
  }
  return parts.join(",")
}

i = 0
while i < 40 {
  s1 = BuildByPlus(500)
  Churn(100)
  if !(s1.len == 1390) {
    <: "FAIL: plus-built string corrupted (len=" + str(s1.len) + ")\n"
    exit(1)
  }
  if !(s1.slice(0, 4) == "0123" && s1.slice(-3) == "499") {
    <: "FAIL: plus-built string content wrong\n"
    exit(1)
  }
  s2 = BuildByJoin(300)
  Churn(100)
  if !(s2.len == 1389) {
    <: "FAIL: join-built string corrupted (len=" + str(s2.len) + ")\n"
    exit(1)
  }
  if !(s2.slice(0, 5) == "p0,p1") {
    <: "FAIL: join-built string content wrong\n"
    exit(1)
  }
  i = i + 1
}

<: "PASS: heavy string construction survives GC\n"
exit(0)