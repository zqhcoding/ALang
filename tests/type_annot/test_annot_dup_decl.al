#!al
# Guard: a second bare declaration of the same name is a compile error
# ("variable 'a' already declared") — declared-once semantics.
a : int = 1
a : int
<: "unreachable"
