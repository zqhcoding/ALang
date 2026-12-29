#!al
# Child fixture: shell commands report their real exit code in the
# process_exit event, for popen and popenBytes alike. The signal death is
# POSIX-only.
import os
import sys

os.popen("exit 3")
os.popenBytes("exit 5")
if sys.platform != "windows" {
    os.popen("kill -TERM $$")
}
print("DONE")
