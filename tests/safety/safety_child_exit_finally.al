#!al
# Child fixture: exit() inside try with a finally pad so a gated parent run
# can observe that finally still runs on the uncatchable unwind.
try {
  exit(2)
} finally {
  print("finally-ran")
}
