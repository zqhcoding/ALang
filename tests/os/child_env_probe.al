#!al
# Child fixture: reports whether the host secret reached its environment.
import os
import sys

env = os.popen("env 2>&1")
if env.find(sys.argv[1]) >= 0 {
    print("SECRET-PRESENT")
} else {
    print("SECRET-ABSENT")
}
print("ENV-PROBE-DONE")
