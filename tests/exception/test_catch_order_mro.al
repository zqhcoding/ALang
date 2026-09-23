#!al
# Positive pins for typed-catch dispatch semantics (SPEC 18.1.5):
#   rule 1: multiple catch blocks match in declaration order, first wins
#   rule 2: match = type(e) is the declared class or a subclass (MRO walk)
#   rule 3: a non-matching filter propagates the exception outward with the
#           original value and type preserved
#   27.2:   runtime errors are typed by their catalog class, so
#           `catch e : RuntimeError` must NOT catch IndexError anymore
# Also pins that a user class name is accepted as a filter grammar-wise and
# simply propagates when nothing of that type flies (permissive filter).

# -- 1. declaration order: Exception declared first wins over ZeroDivisionError
order = ""
try {
  try {
    1 / 0
  } catch e : Exception {
    order = "exception-first"
  } catch e : ZeroDivisionError {
    order = "zde-first"
  }
} catch e {
  order = "propagated"
}
assert(order == "exception-first", %"rule 1: first declared catch wins, got {order}")

# -- 2. MRO: ArithmeticError is a ZeroDivisionError ancestor
mro = ""
try {
  try {
    1 / 0
  } catch e : ArithmeticError {
    mro = %"ancestor-match:{e.className}"
  } catch e : ZeroDivisionError {
    mro = "subclass-branch"
  }
} catch e {
  mro = "propagated"
}
assert(mro == "ancestor-match:ZeroDivisionError", %"rule 2: MRO match, got {mro}")

# -- 3. mismatched value-type filter propagates, value and type intact
propagated = ""
try {
  try {
    throw 42
  } catch e : str {
    propagated = "wrong-branch"
  }
} catch e {
  propagated = %"type={type(e).name} val={e}"
}
assert(propagated == "type=int val=42", %"rule 3: propagate preserves value/type, got {propagated}")

# -- 4. RuntimeError no longer catches IndexError (27.2 migration note)
mig = ""
try {
  [1, 2][9]
} catch e : RuntimeError {
  mig = "runtime-error-caught"
} catch e : IndexError {
  mig = "index-error"
}
assert(mig == "index-error", %"27.2: IndexError must not match RuntimeError, got {mig}")

# -- 5. user class name is a legal filter shape; non-match propagates
class Plain {
  function M() {
    return 1
  }
}
saw = ""
try {
  try {
    throw "x"
  } catch e : Plain {
    saw = "matched-plain"
  }
} catch e {
  saw = %"fell-through:{type(e).name}"
}
assert(saw == "fell-through:str", %"permissive class filter must compile and fall through, got {saw}")

<: "PASS: typed catch order/MRO/migration"
