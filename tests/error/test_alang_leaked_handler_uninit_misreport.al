#!al
# ALang bug: spurious "variable 'y' used before initialization"
#
# Root cause: a `return` inside a try block with TWO catch clauses emits only
# tryDepth_ (=1) Inst_TryExit, but TWO handlers were pushed by Inst_TryEnter.
# One handler LEAKS onto the VM's exceptionHandlers_. When a later unrelated
# runtime error (here: calling an int's noSuchMethod) is thrown,
# routeEvalException routes it to the stale handler whose catchPc belongs to
# LeakHelper's bytecode but is applied to the CALLER's frame -> pc
# misdirection. Execution resumes at a bogus offset and a variable that is
# still the SlotInvalid sentinel gets read -> false "used before
# initialization" error (the variable reported varies with bytecode layout;
# the real error is the illegal method call).
#
# Control: with a single-catch helper (no leak) the same trigger reports the
# real error ("expected object or string slot for CallMethod"), never a
# bogus uninit error.
#
# Expected (buggy):  error: variable 'y' used before initialization
# Expected (fixed):  error: expected object or string slot for CallMethod

import os

# try + TWO catch clauses + return inside try body -> leaks 1 handler.
function LeakHelper() {
  try {
    return "ok"
  } catch e : str {
    return "typed"
  } catch e {
    return "generic"
  }
}

function RunTests() {
  if false {
    t = "never executed"  # t stays uninitialized (SlotInvalid)
  }
  r = LeakHelper()
  <: "R3=OK helper returned: " + r + "\n"
  x = 5
  y = x.noSuchMethod()  # ACTUAL error: int has no such method
  <: "y=" + str(y) + "\n"
}

RunTests()
