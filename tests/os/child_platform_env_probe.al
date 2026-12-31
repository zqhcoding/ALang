#!al
# Child fixture: reports whether the platform-required host variables
# reached its environment. The variable listing goes through the shell so
# the probe itself needs no env.read permission.
import os

listing = os.popen("set 2>&1")
if listing.find("SYSTEMROOT=") < 0 && listing.find("SystemRoot=") < 0 {
    print("SYSTEMROOT-ABSENT")
} else {
    print("SYSTEMROOT-PRESENT")
}
if listing.find("SYSTEMDRIVE=") < 0 && listing.find("SystemDrive=") < 0 {
    print("SYSTEMDRIVE-ABSENT")
} else {
    print("SYSTEMDRIVE-PRESENT")
}
print("ENV-PROBE-DONE")
