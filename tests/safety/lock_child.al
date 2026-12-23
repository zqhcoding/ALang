#!al
import fs
import sys
fs.writeFile(sys.argv[1], "written")
print("lock-child-ok")
