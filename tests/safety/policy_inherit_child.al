#!al
# Nested interpreter fixture: reports what its policy allows and exits with
# code 3 when the probe file was readable, 0 otherwise.
import fs
import os
import sys

probe = sys.argv[1]
outFile = sys.argv[2]
readable = false
try {
    fs.readFile(probe)
    readable = true
    print("READ-OK")
} catch e : CapabilityError {
    print("DENIED")
}
try {
    os.setEnv("AL_INHERITED_OPTIONS", "")
    print("SETENV-OK")
} catch e : PermissionError {
    print("SETENV-REFUSED")
} catch e : CapabilityError {
    print("SETENV-REFUSED")
}
try {
    fs.writeFile(outFile, "abcdefghij0123456789")
    print("WRITE-OK")
} catch e : BudgetExceededError {
    print("BUDGET")
}
if readable {
    exit(3)
}
