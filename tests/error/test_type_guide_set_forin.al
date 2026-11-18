#!al
# Sets are not for-in iterable; the TypeError names the s.toList() route
# instead of a bare type mismatch.
s = {1, 2, 3}
for x : s {
  print(x)
}
