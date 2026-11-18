#!al
# Child fixture: stdout flood so a parent run can observe the output quota.
x = "A".repeat(100)
for i : range(1000) {
  print(x)
}
