# A caught runtime error's string form must point at the THROW site, not at
# the catch site. Two capture defects made cross-module errors report a
# nonsense location:
#   1. ExceptionInfo (filename/lineno/col) was built inside the catch handler
#      with filename() re-read AFTER unwinding - it named the catching frame's
#      module (entry script / another module) while keeping the throw site's
#      line:col, e.g. "<entry>.al:20:10: TypeError" for a throw in
#      "helper.al:10".
#   2. Native exception constructors (throw Exception("...")) received
#      filename_ - the entry script path - instead of the executing frame's
#      module file, so a user throw inside an imported module reported the
#      entry file.
# lineno/col already come from the C++ exception captured at the throw point;
# the filename must come from the same place.

import catch_filename_helper.Probe as Probe
import catch_filename_helper.RaiseInHelper as RaiseInHelper
import catch_filename_helper.SelfCatch as SelfCatch

PASS = 0
FAIL = 0

function check(name, cond) {
    extern PASS
    extern FAIL
    if cond {
        PASS = PASS + 1
        <: "  PASS: " + name + "\n"
    } else {
        FAIL = FAIL + 1
        <: "  FAIL: " + name + "\n"
    }
}

HELPER = "catch_filename_helper.al"
ENTRY = "test_catch_filename_throw_site.al"

# 1. TypeError from an imported module's method, caught in the entry script:
#    file = helper, location pinned to the void-deref statement in the helper.
p = Probe()
try {
    p.Top(3)
    check("helper TypeError thrown", false)
} catch e {
    check("helper TypeError caught", type(e).name == "TypeError")
    s = str(e)
    check("file points at helper", s.contains(HELPER) && !s.contains(ENTRY))
    check(%"location pinned to helper throw site: {s}", s.contains(HELPER + ":10:"))
}

# 2. ArithmeticError from the imported module, same routing.
try {
    p.Divide(1, 0)
    check("helper ArithmeticError thrown", false)
} catch e2 {
    s2 = str(e2)
    check("helper ArithmeticError file", s2.contains(HELPER) && !s2.contains(ENTRY))
}

# 3. User-thrown exception constructed inside the imported module (native
#    exception class ctor must receive the call-site module, not the entry).
try {
    RaiseInHelper()
    check("user throw caught", false)
} catch ue {
    su = str(ue)
    check("user throw file", su.contains(HELPER) && !su.contains(ENTRY))
    check("user throw location pinned", su.contains(HELPER + ":20:"))
}

# 4. Same shape inside a coroutine: the coroutine-slice catch path must
#    preserve the throw-site file too.
coMsg = {}
coRun = function () {
    q = Probe()
    try {
        q.Top(3)
    } catch ce {
        coMsg["s"] = str(ce)
    }
    return void
}
c = co coRun()
c.wait()
check("coroutine catch file points at helper",
      coMsg["s"].contains(HELPER) && !coMsg["s"].contains(ENTRY))

# 5. Thrown and caught inside the same module.
check("helper self-catch file", SelfCatch().contains(HELPER))

# 5. Bare rethrow across a frame: the rethrown error keeps the original
#    throw-site file, not the rethrowing frame's file.
rethrowMsg = {}
relay = function () {
    p2 = Probe()
    try {
        p2.Top(3)
    } catch e3 {
        throw
    }
    return void
}
try {
    relay()
} catch re {
    rethrowMsg["s"] = str(re)
}
check("rethrow keeps helper file",
      rethrowMsg["s"].contains(HELPER) && !rethrowMsg["s"].contains(ENTRY))

<: %"\n{str(PASS)} passed, {str(FAIL)} failed\n"
if FAIL > 0 {
    <: "FAIL\n"
    exit(1)
}
<: "PASS\n"
