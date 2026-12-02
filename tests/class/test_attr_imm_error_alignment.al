#!al
# Guard: fused attr-imm sites align with the generic attr handlers when the
# runtime receiver does not match the compiled layout. A class-name method
# call binds the class object as 'this'; the fused load and store then find
# no object layout and must fall back to the generic handlers, whose failure
# type is AttributeError (catch : AttributeError matches). Before the
# alignment fix these sites raised TypeError (non-object receiver) and
# RuntimeError (index out of range), so the catch filter never matched.

class Base {
  x = 0
  function F() {
    this.x = this.x + 1
    return this.x
  }
  function G() {
    return this.x
  }
}

storeThrew = ""
try {
  Base.F(Base)
} catch e : AttributeError {
  storeThrew = "AttributeError"
} catch e {
  storeThrew = type(e).name
}
assert(storeThrew == "AttributeError", %"fused store on class receiver threw " + storeThrew)

loadThrew = ""
try {
  Base.G(Base)
} catch e : AttributeError {
  loadThrew = "AttributeError"
} catch e {
  loadThrew = type(e).name
}
assert(loadThrew == "AttributeError", %"fused load on class receiver threw " + loadThrew)

print("attr-imm error alignment guard complete")
