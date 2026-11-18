#!al
# Fixture: a compile-time type error; the run --json envelope must report
# the diagnostic with the [AL2001] code and never execute the print.
x : int = "s"
print("NO-EXEC")
