# Test os error paths - SPEC 12.3.8
import os

# All functions handle wrong arg types gracefully

# getEnv type/arg-count errors
assert(os.getEnv(42) == "")
assert(os.getEnv(void) == "")
assert(os.getEnv(true) == "")
assert(os.getEnv([1, 2]) == "")
assert(os.getEnv() == "")

# setEnv type/arg-count errors
assert(os.setEnv(42, "x") == false)
assert(os.setEnv("x", 42) == false)
assert(os.setEnv(void, "x") == false)
assert(os.setEnv("x", void) == false)
assert(os.setEnv("x") == false)
assert(os.setEnv() == false)

# unsetEnv type/arg-count errors
assert(os.unsetEnv(42) == false)
assert(os.unsetEnv(void) == false)
assert(os.unsetEnv(true) == false)
assert(os.unsetEnv() == false)

# system type/arg-count errors
assert(os.system(42) == -1)
assert(os.system(void) == -1)
assert(os.system(true) == -1)
assert(os.system() == -1)

# popen type/arg-count errors
assert(os.popen(42, "r") == "")
assert(os.popen("echo", 42) == "")
assert(os.popen(void, "r") == "")
assert(os.popen("echo") == "")
assert(os.popen() == "")

# popenBytes type/arg-count errors (returns empty bytes)
assert(os.popenBytes(42, "r").len == 0)
assert(os.popenBytes("echo", 42).len == 0)
assert(os.popenBytes(void, "r").len == 0)
assert(os.popenBytes("echo").len == 0)
assert(os.popenBytes().len == 0)

# chDir type/arg-count errors
assert(os.chDir(42) == false)
assert(os.chDir(void) == false)
assert(os.chDir(true) == false)
assert(os.chDir() == false)

# uname ignores everything (returns dict)
r1 = os.uname()
assert(type(r1).name == "dict")
r2 = os.uname(42)
assert(type(r2).name == "dict")
r3 = os.uname(void)
assert(type(r3).name == "dict")

# pid ignores everything (returns int > 0)
assert(type(os.pid()).name == "int")
assert(type(os.pid(42)).name == "int")
assert(type(os.pid(void)).name == "int")

# ppid ignores everything (returns int)
assert(type(os.ppid()).name == "int")
assert(type(os.ppid(42)).name == "int")
assert(type(os.ppid(void)).name == "int")

# getTermSize ignores everything
assert(type(os.getTermSize()).name == "dict")
assert(type(os.getTermSize(42)).name == "dict")
assert(type(os.getTermSize(void)).name == "dict")

# getCwd ignores everything (returns string)
assert(type(os.getCwd()).name == "str")
assert(type(os.getCwd(42)).name == "str")
assert(type(os.getCwd(void)).name == "str")

print("test_os_errors: PASS")
