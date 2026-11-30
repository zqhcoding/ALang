#!al
# Child fixture: one os-module path operation chosen by argv, so a gated
# parent run can observe both the capability decision and the real effect
# for a tilde-spelled path. chdir reports the resulting cwd; chmod reports
# the resulting permission bits (low 9 bits of the file mode).
import fs
import os
import sys

op = sys.argv[1]
p = sys.argv[2]
if op == "chdir" {
  os.chDir(p)
  print("CWD=" + os.getCwd())
} else if op == "chmod" {
  os.chmod(p, 384)
  print("MODE=" + str(fs.stat(p).mode % 512))
}
