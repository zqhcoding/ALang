#!al
# Child fixture: one fs.write to the path given as argv[1], so a gated
# parent run can observe the capability decision for a tilde-spelled path.
import fs
import sys

fs.writeFile(sys.argv[1], "tilde")
print("WROTE")
