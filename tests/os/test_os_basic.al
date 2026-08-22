# Test os module
import os

# getpid
<: os.pid()
<: "\n"

# getEnv/setEnv
os.setEnv("ALANG_TEST_VAR", "hello")
<: os.getEnv("ALANG_TEST_VAR")
<: "\n"

# getCwd
<: os.getCwd()
<: "\n"

# uname
info = os.uname()
<: info["sysname"]
<: "\n"
<: info["machine"]
<: "\n"

# popen (execute command and get output)
<: os.popen("echo hello_os", "r")
<: "\n"