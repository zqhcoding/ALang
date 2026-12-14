#!al
# A name whose first binding happens inside a branch that not every path
# assigns (here: a constant-false branch, so no path ever assigns it) cannot
# be read: the read is a compile error.
if false {
    neverAssigned = 1
}
<: neverAssigned
