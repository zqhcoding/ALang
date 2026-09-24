#!al
# SPEC 7.5.9: attribute-held callables dispatch on method-not-found
# Declared attr assigned a closure, called via this (no receiver injection).
captured = []
class Logger {
  _sink = void
  function Attach(fn) {
    this._sink = fn
    return void
  }
  function Emit(msg) {
    this._sink(msg)
    return void
  }
}
lg = Logger()
lg.Attach(function(m) { captured.append(m) })
lg.Emit("hello")
lg.Emit("world")
assert(len(captured) == 2)
assert(captured[0] == "hello")
assert(captured[1] == "world")

# External call + kw args on an attribute-held callable.
class Host {
  function Run() {
    return this.op(a=1, b=2)
  }
}
h = Host()
h.op = function(a, b) { return a * 100 + b }
assert(h.Run() == 102)
assert(h.op(3, 4) == 304)

# A declared method wins over a same-named attribute.
class Shadow {
  function Call() { return "method" }
}
s = Shadow()
s.Call = function() { return "attr" }
assert(s.Call() == "method")
<: "PASS: §7.5.9 attribute-held callables\n"
