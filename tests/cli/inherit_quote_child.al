#!al
# Nested interpreter fixture: reports what its inherited policy allows for the
# granted path and for a path outside the grant, through a file inside the
# grant.
import capability
import fs
import sys

target = sys.argv[1]
denied = sys.argv[2]
report = sys.argv[3]
lines = ""
if capability.query("fs.write", target) {
    lines = lines + "QUERY-GRANTED\n"
} else {
    lines = lines + "QUERY-MISSING\n"
}
if capability.query("fs.write", denied) {
    lines = lines + "QUERY-OUTSIDE-GRANTED\n"
} else {
    lines = lines + "QUERY-OUTSIDE-DENIED\n"
}
try {
    fs.writeFile(target, "x")
    lines = lines + "WRITE-OK\n"
} catch e : CapabilityError {
    lines = lines + "WRITE-DENIED\n"
}
try {
    fs.writeFile(denied, "x")
    lines = lines + "OUTSIDE-ALLOWED\n"
} catch e : CapabilityError {
    lines = lines + "OUTSIDE-DENIED\n"
}
fs.writeFile(report, lines)
