#!al
# Blue-team GC/RC test: intrinsic object-building paths under forced GC.
# Exercises the C++ paths that manually balance GcRef/GcUnref around a
# freshly-GcNew'd Object + child containers (split/join/slice/~arr/range
# and the list/dict/set intrinsics). ALANG_GC_THRESHOLD=1 forces Collect on
# every GcNew so any RC imbalance (double-free / premature free) surfaces
# as a crash or corrupted value within a few iterations.

function Check(name, cond) {
  if cond {
    <: "OK: " + name + "\n"
  } else {
    <: "FAIL: " + name + "\n"
    exit(1)
  }
}

# ---- split: builds Object + Array with manual refcounts ----
# NOTE: uses a variable receiver; literal-receiver form ("a,b".split())
# is broken by a parser bug (see reviews/issues/issue_0).
function T1() {
  i = 0
  while i < 300 {
    s = "a,b,c,d,e"
    parts = s.split(",")
    Check("split len", parts.len == 5)
    Check("split elem", parts[0] == "a" && parts[4] == "e")
    i = i + 1
  }
}

# ---- split with empty delimiter (UTF-8 char split) ----
function T2() {
  i = 0
  while i < 200 {
    s = "héllo"
    cs = s.split("")
    Check("charsplit len", cs.len == 5)
    Check("charsplit", cs[0] == "h" && cs[1] == "é")
    i = i + 1
  }
}

# ---- join: builds a string from an array ----
function T3() {
  i = 0
  while i < 300 {
    a = ["x", "y", "z"]
    s = a.join("-")
    Check("join", s == "x-y-z")
    i = i + 1
  }
}

# ---- slice (string): creates substrings ----
function T4() {
  i = 0
  while i < 300 {
    s = "0123456789"
    s1 = s.slice(2, 7)
    Check("strslice", s1 == "23456")
    s2 = s.slice(-3)
    Check("strslice-neg", s2 == "789")
    s3 = s.slice(0, 10, 2)
    Check("strslice-step", s3 == "02468")
    i = i + 1
  }
}

# ---- slice (array): builds a new array ----
function T5() {
  i = 0
  while i < 300 {
    a = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9]
    b = a.slice(2, 6)
    Check("arrslice", b.len == 4 && b[0] == 2 && b[3] == 5)
    c = a.slice(0, 10, 3)
    Check("arrslice-step", c.len == 4 && c[0] == 0 && c[3] == 9)
    d = a.slice(-2)
    Check("arrslice-neg", d.len == 2 && d[0] == 8)
    i = i + 1
  }
}

# ---- ~arr (reverse): returns new array ----
function T6() {
  i = 0
  while i < 300 {
    a = [1, 2, 3, 4]
    r = ~a
    Check("tilde-rev", r[0] == 4 && r[3] == 1)
    i = i + 1
  }
}

# ---- range() intrinsics: builds list objects ----
function T7() {
  i = 0
  while i < 300 {
    r = range(5)
    Check("range", r.len == 5 && r[4] == 4)
    r2 = range(3, 8)
    Check("range2", r2.len == 5 && r2[0] == 3)
    r3 = range(5, 0, -1)
    Check("range3", r3.len == 5 && r3[0] == 5 && r3[4] == 1)
    i = i + 1
  }
}

# ---- nested container building through intrinsics ----
function T8() {
  i = 0
  while i < 300 {
    d = {}
    j = 0
    while j < 10 {
      d["k" + str(j)] = [j, str(j)]
      j = j + 1
    }
    Check("nested dict len", d.len == 10)
    Check("nested dict val", d["k3"][0] == 3 && d["k3"][1] == "3")
    i = i + 1
  }
}

T1()
T2()
T3()
T4()
T5()
T6()
T7()
T8()
<: "ALL RC/GC intrinsic-balance tests passed.\n"