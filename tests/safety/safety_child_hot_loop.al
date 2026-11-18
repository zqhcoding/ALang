#!al
# Child fixture: an endless hot loop so a budgeted parent run can observe
# the wall-clock budget decision on this exact loop.
x = 0
while true {
  x = x + 1
}
