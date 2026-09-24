#!al
# Guard: eval() with a syntactically invalid program must surface a
# diagnostic, not silently yield void (SPEC 18.6 eval row).
#
# History: eval("1 +") used to return void silently -- the dangling operator
# made the parser drop the statement, and eval compiled an empty module.
# Fixed in the parser (a consumed operator with no right operand is a hard
# syntax error, not a dropped statement); eval/exec now surface compile
# failures as a catchable RuntimeError per SPEC 18.6.
#
# Expected after fix: the compile failure throws a catchable RuntimeError
# with the "eval: syntax error:" message prefix; runtime errors inside eval
# stay catchable as before.

caught = ""
try {
  v = eval("1 +")
  assert(false, %"eval syntax error must not return silently, got type={type(v).name}")
} catch e : RuntimeError {
  caught = e.message
}
assert(caught.find("eval: syntax error") == 0,
       %"eval compile failure must throw RuntimeError with syntax-error message, got: {caught}")

# exec shares the path (statement context, exec: prefix)
caughtExec = ""
try {
  exec("1 +")
} catch e : RuntimeError {
  caughtExec = e.message
}
assert(caughtExec.find("exec: syntax error") == 0,
       %"exec compile failure must throw RuntimeError with syntax-error message, got: {caughtExec}")

# Runtime errors inside eval remain catchable exceptions (no behavior change)
caughtRt = ""
try {
  eval("undefined_sym + 1")
} catch e {
  caughtRt = e.className
}
assert(caughtRt != "", "eval runtime errors must stay catchable")

<: "PASS: eval compile failure is a catchable diagnostic"
