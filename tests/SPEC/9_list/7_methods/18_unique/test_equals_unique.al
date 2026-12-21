#!al
# SPEC 9.7.18: unique() follows ==, so instances of a class that defines
# __equals merge, and the list methods that look elements up do the same.
class Key {
  _k = ""
  function Set(k) { _k = k }
  function __equals(other) { return _k == other._k }
}

function KeyOf(k) {
  key = Key()
  key.Set(k)
  return key
}

list = [KeyOf("a"), 1, KeyOf("b"), 1.0, KeyOf("a"), KeyOf("b")]
uniq = list.unique()
assert(uniq.len == 3, "equal instances merge and keep the first one, got " + str(uniq.len))
assert(uniq[1] == 1, "1 and 1.0 still merge")
assert(list.count(KeyOf("a")) == 2, "count follows __equals")
assert(list.index(KeyOf("b")) == 2, "index follows __equals")
assert(list.contains(KeyOf("a")), "contains follows __equals")
list.remove(KeyOf("a"))
assert(list.count(KeyOf("a")) == 1, "remove drops the first equal element")
<: "PASS: unique with __equals\n"
