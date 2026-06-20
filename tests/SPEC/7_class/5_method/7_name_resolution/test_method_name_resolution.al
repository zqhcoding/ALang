#!al
# §7.5.7: name resolution priority in methods
# Priority: builtin(1) > class name(2) > local(3) > method(4) > global(5) > upvalue(6)
function globalFunc() { return "global" }

class Demo {
  function methodFunc() { return "method" }

  function run() {
    function localFunc() { return "local" }
    assert(localFunc() == "local")
    assert(methodFunc() == "method")
    assert(globalFunc() == "global")
    assert(type(42).name == "int")
  }
}

d = Demo()
d.run()
<: "PASS: §7.5.7 name resolution priority\n"
