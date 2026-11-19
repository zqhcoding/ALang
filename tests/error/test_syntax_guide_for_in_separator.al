#!al
# Guiding error: `for x in arr` (a Python/JS-style spelling) names the real
# fix -- the ALang for-in separator is ':'.
arr = [1, 2]
for x in arr {
  print(x)
}
