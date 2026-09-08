#!al
import os
assert(type(os).name == "object")
e = os.getEnv("HOME")
assert(e != void)
assert(os.pid() > 0)
info = os.uname()
assert(info["sysname"] != void)
assert(type(info["sysname"]).name == "str")
