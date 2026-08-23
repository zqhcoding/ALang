# KNOWN COMPILER BUG — postfix type annotation used as a call argument
#
# Location: expression parser (brace/tracking mis-handled around annotated
# expressions inside argument lists). Assignment-context annotations work.
#
# Expected behavior after fix: all four cases print without diagnostics.
#
# Observed today (varies by callee kind — all wrong):
#   native call     -> [/lang/c/parser/parser.cc:1801 ParseTry] error:
#                      expected } after try body
#                      (+ bogus "invalid function definition" warning)
#   user function   -> warning: can not handle token: [Separator: )]
#   class method    -> warning: can not handle token: [Separator: :]
#
# Workaround used in production code: bind the conversion to a local first
# (`f = float(ts)`), never annotate inline inside an argument list.

# Baseline that WORKS: annotation in assignment statement.
x = 5 : int

import time

function Double(v) {
    return v * 2
}

class Box {
    method Scale(v) {
        return v * 3
    }
}

# Case 1 (BROKEN): annotation as argument to a NATIVE module function.
r1 = time.strftime("%Y-%m-%d", 1786929822.0 : float)

# Case 2 (BROKEN): annotation as argument to a plain USER function.
r2 = Double(21 : int)

# Case 3 (BROKEN): annotation as argument to a CLASS METHOD.
b = Box()
r3 = b.Scale(7 : int)

<: "baseline x=" + str(x)
<: "native=" + str(r1)
<: "user fn=" + str(r2)
<: "method=" + str(r3)
