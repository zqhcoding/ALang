#!al
# Child fixture: shell commands report their real exit code in the
# process_exit event, for popen and popenBytes alike.
import os

os.popen("exit 3")
os.popenBytes("exit 5")
os.popen("kill -TERM $$")
print("DONE")
