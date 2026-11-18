#!al
# Child fixture: try to intercept exit() so the parent can compare the
# ungated (catchable) and gated (uncatchable) contracts.
try {
  exit(3)
} catch e : SystemExit {
  print("CAUGHT-EXIT")
}
print("after")
