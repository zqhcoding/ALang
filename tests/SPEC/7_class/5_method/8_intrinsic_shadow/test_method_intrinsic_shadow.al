#!al
# builtin symbol shadowing vs class method name collision
#
# Verified rules:
# 1. A class method whose name collides with a global intrinsic (e.g. `format`)
#    is NOT resolved by a bare call inside another method — the bare name
#    resolves to the global intrinsic (priority #1). Class methods must be
#    called via explicit `this.`/`self.`.
# 2. Module-level variable assignment (format = "x") shadows the intrinsic for
#    the whole module — subsequent references resolve to the user binding.
class Demo {
  function format(x) {
    return "class-format:" + str(x)
  }

  function Bare() {
    return format("arg")       # global format(x, spec) intrinsic -> ToString
  }

  function Explicit() {
    return this.format("arg")  # class method
  }

  function SelfExplicit() {
    return self.format("arg")  # class method
  }
}

d = Demo()
assert(d.Bare() == "arg", "bare format() resolves to global intrinsic")
assert(d.Explicit() == "class-format:arg", "this.format() calls class method")
assert(d.SelfExplicit() == "class-format:arg", "self.format() calls class method")

# Module-level assignment shadows the intrinsic for the whole module.
format = "user-string"
function GetFmt() {
  extern format
  return format
}
assert(GetFmt() == "user-string", "module var shadows intrinsic in fn scope")

# A module-level for-in element named like a built-in shadows the intrinsic
# inside the loop: in-loop reads see the element, the builtin is restored
# when the loop ends, and a later assignment rebinds the name the same way a
# module-level assignment does.
idSeen = []
for id : ["open", "save"] {
  idSeen.append(id)
}
assert(idSeen[0] == "open" && idSeen[1] == "save", "loop element shadows builtin intrinsic")
# The element binding dies with the loop: the builtin becomes reachable
# again (a loop element is a loop-scoped binding, module level included).
assert(type(id).name == "intrinsic", "the builtin recovers when the loop ends")
id = "rebound"
assert(id == "rebound", "assignment rebinds the loop-bound name")

<: "PASS: builtin shadowing vs class method\n"
