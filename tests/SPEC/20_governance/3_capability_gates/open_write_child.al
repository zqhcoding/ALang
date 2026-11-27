#!al
# Child fixture: open(path, "w") so a gated parent run can observe the
# mode-based fs.write decision on the open call itself. The target path
# arrives as argv[1]; the marker prints only after the handle write and
# close succeed.
import fs
import sys

path = sys.argv[1]
f = fs.open(path, "w")
f.write("gated")
f.close()
print("WROTE")
