#!al
# Child fixture: one uncaught runtime error so a parent run can observe the
# diagnostic stream placement.
print("CHILD-OK-OUTPUT")
1 / 0
