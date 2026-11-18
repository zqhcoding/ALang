#!al
# Child fixture: one os.system call so a gated parent run can observe the
# spawn capability decision.
import os

os.system("echo spawned")
