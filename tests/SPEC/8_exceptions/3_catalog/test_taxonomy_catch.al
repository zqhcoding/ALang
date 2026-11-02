#!al
# SPEC 8.3.1/SPEC 8.3.5: exception taxonomy -- precise catch filtering and
# backward-compatible subclass behavior after the classification evolution.

# --- NameError: use-before-initialization ---
try {
  y : int
  z = y + 1
} catch e : NameError {
  assert(type(e).name == "NameError")
} catch e {
  assert(false, "expected NameError, got: " + type(e).name)
}

# --- IndexError: subscript out of range ---
try {
  a = [1, 2, 3]
  b = a[9]
  assert(false, "subscript should throw")
} catch e : IndexError {
  assert(type(e).name == "IndexError")
} catch e {
  assert(false, "expected IndexError, got: " + type(e).name)
}

# --- IndexError: empty-container pop (LookupError family) ---
try {
  e1 = []
  e1.pop()
  assert(false, "pop on empty should throw")
} catch e : LookupError {
  assert(type(e).name == "IndexError")
} catch e {
  assert(false, "expected LookupError family, got: " + type(e).name)
}

# --- KeyError: dict key not found ---
try {
  d = {"a": 1}
  v = d["missing"]
  assert(false, "missing key should throw")
} catch e : KeyError {
  assert(type(e).name == "KeyError")
} catch e {
  assert(false, "expected KeyError, got: " + type(e).name)
}

# --- TypeError: operand type mismatch (moved from RuntimeError) ---
try {
  r = 1 - "x"
  assert(false, "int - string should throw")
} catch e : TypeError {
  assert(type(e).name == "TypeError")
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}

# --- ValueError: invalid literal ---
try {
  n = int("abc")
  assert(false, "int(abc) should throw")
} catch e : ValueError {
  assert(type(e).name == "ValueError")
} catch e {
  assert(false, "expected ValueError, got: " + type(e).name)
}

# --- AttributeError: unknown method (snake_case rejection) ---
try {
  s = "x"
  u = s.to_list()
  assert(false, "snake_case method should throw")
} catch e : AttributeError {
  assert(type(e).name == "AttributeError")
} catch e {
  assert(false, "expected AttributeError, got: " + type(e).name)
}

# --- NotImplementedError: defined per spec SPEC 8.3.5 (reserved; the slice-assignment
# trigger is currently rejected at compile time, so no in-language catch test) ---

# --- Compat: subclass catches keep working through the hierarchy ---
try {
  q = 1 - "x"
} catch e : Exception {
  assert(type(e).name == "TypeError")
}
try {
  arr2 = [1, 2, 3]
  z2 = arr2[99]
} catch e : Exception {
  assert(type(e).name == "IndexError")
}
try {
  w = int("abc")
} catch e : Error {
  assert(type(e).name == "ValueError")
}
try {
  g = [1, 2, 3]
  h = g[99]
} catch e {
  assert(type(e).name == "IndexError")
}

# --- str(e) carries the type prefix for typed classes ---
try {
  k = [1][5]
} catch e2 {
  s = str(e2)
  assert(s.find("IndexError: ") >= 0)
}

<: "PASS: §8.3.1/§8.3.5 exception taxonomy catch filtering"
