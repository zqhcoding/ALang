#!al
# §7.5.7: name resolution priority in methods
# Priority: builtin(1) > class name(2) > local(3) > method(4) > global(5) > upvalue(6)
# Note: class name has strict priority — if a same-named function/method exists,
# the compiler still generates NewObject and errors rather than falling back.
function GlobalFunc() { return "global" }

class Demo {
  function MethodFunc() { return "method" }

  function Run() {
    function LocalFunc() { return "local" }
    assert(LocalFunc() == "local")
    assert(MethodFunc() == "method")
    assert(GlobalFunc() == "global")
    assert(type(42).name == "int")
  }
}

d = Demo()
d.Run()
<: "PASS: §7.5.7 name resolution priority\n"
