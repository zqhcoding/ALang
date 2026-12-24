#!al
# Fixture: raise capability events whose resource carries a control
# character. Three denied reads name a tab, a carriage return and a U+0001
# byte in the path; a shell command carries a tab in its text; three
# capability revokes name the same three shapes.
import capability
import fs
import os
import sys

base = sys.argv[1]
try {
    fs.readFile(base + "/tab\there.txt")
} catch e : CapabilityError {
}
try {
    fs.readFile(base + "/cr\rhere.txt")
} catch e : CapabilityError {
}
try {
    fs.readFile(base + "/ctl" + chr(1) + "here.txt")
} catch e : CapabilityError {
}
os.system("echo a\there")
capability.revoke("fs.write", "revoke\tname")
capability.revoke("fs.write", "revoke\rname")
capability.revoke("fs.write", "revoke" + chr(1) + "name")
