#!al
# Section 12.4, child containers: reading a child container out of an
# observed container gives the child the same observers, whichever read form
# hands the child out. The subscript form propagates. The other read forms
# in the read-event table raise the parent's event but hand the child out
# without observers: a later element read or write on that child raises
# nothing, so a dependency tracker never sees it.
#
# Observed (2026-12-16, deployed binary), child element read after the
# hand-out:
#   dict subscript d["items"]     -> ["R:items@parent=true", "R:0@parent=false"]
#   dict dot-read  d.items        -> ["R:items@parent=true"]
#   dict get()     d.get("items") -> ["R:items@parent=true"]
#   dict values()                 -> ["R:items@parent=true"]
#   dict items()                  -> ["R:items@parent=true"]
#   list for-in                   -> ["R:0@parent=true"]
#   list map(), filter(), reduce() -> ["R:0@parent=true"]
#   list iter()/next()            -> ["R:0@parent=true"]
#   list reversed()               -> ["R:0@parent=true"]
#   list first()                  -> ["R:0@parent=true"]
# Expected: every form ends with the child element read "R:0@parent=false".

function Track(d) {
    rec = {"keys": []}
    d.observeRead(function(c, k) {
        rec["keys"].append("R:" + str(k) + "@parent=" + str(id(c) == id(d)))
    })
    d.observeWrite(function(c, op, k, v, old) {
        rec["keys"].append("W:" + op + ":" + str(k) + "@parent=" + str(id(c) == id(d)))
    })
    return rec
}

# Control: the subscript form.
d = {"items": [1, 2]}
r = Track(d)
child = d["items"]
x = child[0]
assert(len(r["keys"]) == 2 && r["keys"][1] == "R:0@parent=false", "subscript hand-out, got " + str(r["keys"]))

# Dot-read hand-out, then an element read and an element write on the child.
d = {"items": [1, 2]}
r = Track(d)
child = d.items
x = child[0]
assert(len(r["keys"]) == 2 && r["keys"][1] == "R:0@parent=false",
       "dot-read hand-out: the child read raises its event, got " + str(r["keys"]))
child[1] = 9
assert(len(r["keys"]) == 3 && r["keys"][2] == "W:set:1@parent=false",
       "dot-read hand-out: the child write raises its event, got " + str(r["keys"]))

# The loss does not depend on integer storage.
d = {"items": ["a", "b"]}
r = Track(d)
child = d.items
x = child[0]
assert(len(r["keys"]) == 2 && r["keys"][1] == "R:0@parent=false",
       "dot-read hand-out of a string list, got " + str(r["keys"]))

d = {"items": [1, 2]}
r = Track(d)
child = d.get("items")
x = child[0]
assert(len(r["keys"]) == 2 && r["keys"][1] == "R:0@parent=false", "get() hand-out, got " + str(r["keys"]))

d = {"items": [1, 2]}
r = Track(d)
for v : d.values() {
    x = v[0]
}
assert(len(r["keys"]) == 2 && r["keys"][1] == "R:0@parent=false", "values() hand-out, got " + str(r["keys"]))

lst = [[1, 2]]
r = Track(lst)
for v : lst {
    x = v[0]
}
assert(len(r["keys"]) == 2 && r["keys"][1] == "R:0@parent=false", "list for-in hand-out, got " + str(r["keys"]))

lst = [[1, 2]]
r = Track(lst)
m = lst.map(function(v) { return v[0] })
assert(len(r["keys"]) == 2 && r["keys"][1] == "R:0@parent=false", "list map() hand-out, got " + str(r["keys"]))

d = {"items": [1, 2]}
r = Track(d)
for p : d.items() {
    x = p[1][0]
}
assert(len(r["keys"]) == 2 && r["keys"][1] == "R:0@parent=false", "items() hand-out, got " + str(r["keys"]))

lst = [[1, 2]]
r = Track(lst)
m = lst.filter(function(v) { return v[0] > 0 })
assert(len(r["keys"]) == 2 && r["keys"][1] == "R:0@parent=false", "list filter() hand-out, got " + str(r["keys"]))

lst = [[1, 2]]
r = Track(lst)
m = lst.reduce(function(acc, v) { return v[0] }, 0)
assert(len(r["keys"]) == 2 && r["keys"][1] == "R:0@parent=false", "list reduce() hand-out, got " + str(r["keys"]))

lst = [[1, 2]]
r = Track(lst)
it = iter(lst)
v = next(it)
x = v[0]
assert(len(r["keys"]) == 2 && r["keys"][1] == "R:0@parent=false", "list iter()/next() hand-out, got " + str(r["keys"]))

lst = [[1, 2]]
r = Track(lst)
for v : reversed(lst) {
    x = v[0]
}
assert(len(r["keys"]) == 2 && r["keys"][1] == "R:0@parent=false", "reversed() hand-out, got " + str(r["keys"]))

lst = [[1, 2]]
r = Track(lst)
f = lst.first()
x = f[0]
assert(len(r["keys"]) == 2 && r["keys"][1] == "R:0@parent=false", "list first() hand-out, got " + str(r["keys"]))
