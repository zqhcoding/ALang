# Test os module
import os

# getpid
<: os.pid()
<: "\n"

# getenv/setenv
os.setenv("ALANG_TEST_VAR", "hello")
<: os.getenv("ALANG_TEST_VAR")
<: "\n"

# getcwd
<: os.getcwd()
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