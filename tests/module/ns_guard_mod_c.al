#!al
# ns_guard_mod_c.al -- leaf module of the namespace-GC guard chain: carries
# module-level state (counter, list, dict) and a class, so the guard test can
# verify that a transitively-imported module's globals survive GC rounds.

Count = 0
Items = ["seed"]
Notes = {"stage": "init"}

function Bump(n) {
  extern Count
  Count = Count + n
  return Count
}

function Record(key, value) {
  Notes[key] = value
  Items.push(key)
  return len(Items)
}

function Describe() {
  return %"c:count={Count} items={len(Items)} stage={Notes[\"stage\"]}"
}

class Widget {
  label = ""
  clicks = 0

  function Set(label) {
    this.label = label
    return this
  }

  function Click(n) {
    this.clicks = this.clicks + n
    return this.clicks
  }
}

# MakeBound: returns an inner function that reads this module's globals
# through the outer scope, so the closure captures this module's namespace
# slot as an upvalue (the FA highlighter-closure shape).
function MakeBound() {
  total = 0
  return function(n) {
    extern total
    total = total + n
    return Count + total + len(Items)
  }
}

