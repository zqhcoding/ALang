# SPEC 12.3.5 alignment guards: no silent truncation or wrong-typed defaults
import array

# --- zeros/ones: non-int dims -> TypeError (was silent float truncation) ---
try {
  array.zeros(2.5)
  assert(false, "float dim should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}
try {
  array.zeros("3")
  assert(false, "str dim should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}
try {
  array.ones(2, 1.5)
  assert(false, "float col should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}
# Valid dims still work; r<=0 -> ValueError
assert(array.zeros(2, 3).shape.len == 2)
try {
  array.zeros(0)
  assert(false)
} catch e : ValueError {
}

# --- eye: non-int n -> TypeError; n<=0 -> ValueError ---
try {
  array.eye(2.9)
  assert(false, "float n should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}
try {
  array.eye(-1)
  assert(false)
} catch e : ValueError {
}

# --- arange: non-num args -> TypeError ---
try {
  array.arange("10")
  assert(false, "str stop should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}
try {
  array.arange(0, 10, "2")
  assert(false, "str step should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}
# float args are fine
assert(array.arange(0.5, 2.5, 0.5).size == 4)

# --- ndarray([]) -> ValueError ---
try {
  array.ndarray([])
  assert(false, "empty list should throw ValueError")
} catch e : ValueError {
} catch e {
  assert(false, "expected ValueError, got: " + type(e).name)
}
try {
  array.ndarray([[]])
  assert(false, "empty inner list should throw ValueError")
} catch e : ValueError {
} catch e {
  assert(false, "expected ValueError, got: " + type(e).name)
}

# --- zerosLike/onesLike: non-ndarray -> TypeError ---
try {
  array.zerosLike([1, 2, 3])
  assert(false, "list input should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}
try {
  array.onesLike(42)
  assert(false, "int input should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}

# --- diag: 2D ndarray -> ValueError; non-numeric list -> ValueError ---
try {
  array.diag(array.zeros(2, 2))
  assert(false, "2D ndarray should throw ValueError")
} catch e : ValueError {
} catch e {
  assert(false, "expected ValueError, got: " + type(e).name)
}
try {
  array.diag([1, "a"])
  assert(false, "non-numeric list should throw ValueError")
} catch e : ValueError {
} catch e {
  assert(false, "expected ValueError, got: " + type(e).name)
}

# --- norm: p < 1 -> ValueError; non-num p -> TypeError ---
v = array.ndarray([3, 4])
try {
  v.norm(0.5)
  assert(false, "p<1 should throw ValueError")
} catch e : ValueError {
} catch e {
  assert(false, "expected ValueError, got: " + type(e).name)
}
try {
  v.norm(-1)
  assert(false)
} catch e : ValueError {
}
try {
  v.norm("2")
  assert(false, "str p should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}
assert(v.norm() == 5.0)
assert(v.norm(1) == 7.0)

# --- apply: non-num return -> TypeError ---
try {
  v.apply(function(x) {
    return "not a number"
  })
  assert(false, "non-num return should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}
doubled = v.apply(function(x) {
  return x * 2
})
assert(doubled.at(0) == 6.0 && doubled.at(1) == 8.0)

# --- reshape: non-int dims -> TypeError ---
try {
  v.reshape(2.5)
  assert(false, "float dim should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}

print("test_array_spec_alignment: PASS")
