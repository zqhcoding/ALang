# keyword arguments -- native module functions
# native functions registered via RegisterFunctionN carry parameter names and accept keyword args.
import testNativeMod

# arguments reorder by name, independent of declaration order
assert(testNativeMod.kw(a=1, b="x", c=true) == "a=int,b=str,c=bool")
assert(testNativeMod.kw(c=true, a=1, b="x") == "a=int,b=str,c=bool")

# positional + keyword mix (positional first)
assert(testNativeMod.kw(1, c=false) == "a=int,b=void,c=bool")

# absent optional parameters arrive as void (LANG_SLOT_VOID detection)
assert(testNativeMod.kw(c=true) == "a=void,b=void,c=bool")

# a keyword-arg native function may block via CoroBlock; behavior stays consistent across resume
function KwYieldRunner(x) {
  return testNativeMod.kw_yield(x=x)
}
c = co KwYieldRunner("hello")
assert(c.result == "yield:hello")

# keyword args on a function without registered names raise
try {
  testNativeMod.return_arg(0, x=1)
  assert(false)
} catch e {
  assert(true)
}

# unknown name / duplicate / excess positional args all raise
try {
  testNativeMod.kw(a=1, z=2)
  assert(false)
} catch e {
  assert(true)
}
try {
  testNativeMod.kw(1, a=2)
  assert(false)
} catch e {
  assert(true)
}
try {
  testNativeMod.kw(1, "x", true, 9)
  assert(false)
} catch e {
  assert(true)
}

<: "native kwargs: PASS"