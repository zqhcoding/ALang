#!al
# ALang bug: `return` inside a catch body leaks the sibling catch handlers.
#
# Root cause (compiler): CompileTry widened tryDepth_ only around the TRY body,
# not around catch bodies. The VM pops the caught clause's own handler when
# routing an exception, but the sibling catch handlers (and finally handler)
# stay live on the VM's global exceptionHandlers_ stack; a `return` from the
# catch body emitted zero Inst_TryExit for them, so they LEAKED with a stale
# frameDepth. A later, unrelated exception popped the stale handler and the
# VM applied it blindly: frame_->pc = stale catchPc inside a FOREIGN frame ->
# garbage bytecode execution. Observed shapes: uncaught exception silently
# swallowed (execution continued after the throwing call), or pc landing in
# a neighboring code's instructions -> heap corruption / SIGABRT "double free
# or corruption (out)" in Frame::~Frame (freeloop: exit(1) after a broken
# JSON config crashed instead of aborting cleanly).
#
# Fix: (1) CompileTry widens tryDepth_ by the live outer handler count around
# each catch body, so return/break/continue emit matching Inst_TryExit.
# (2) VM defense: exception-handler search skips stale handlers (recorded
# codeIndex no longer matches the frame at the recorded depth), and
# InstReturnVal guards the empty-operand-stack explicit return.
#
# Expected (buggy): no error at all, "UNREACHABLE" printed, exit 0
#                   (exception hijacked into the stale handler)
# Expected (fixed): the real uncaught error reported with a caret span
#                   pointing at the `throw "fatal"` line, exit 1

function Leaky(input) {
  try {
    throw "not found"
  } catch e : str {
    return "none"  # return INSIDE catch #1: used to leak the catch-all handler
  } catch e {
    return "other"
  }
}

function Chain() {
  return Leaky(["a"])
}

r = Chain()
assert(r == "none")

function Thrower() {
  throw "fatal"
}

Thrower()
<: "UNREACHABLE"
