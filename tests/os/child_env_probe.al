#!al
# Child fixture: reports whether the host secret reached its environment.
import os
import sys

listing = "env 2>&1"
if sys.platform == "windows" {
    listing = "set 2>&1"
}
env = os.popen(listing)
if env.find(sys.argv[1]) >= 0 {
    print("SECRET-PRESENT")
} else {
    print("SECRET-ABSENT")
}
print("ENV-PROBE-DONE")
