#!al
# §24: Environment Variables
# Validates os.getEnv/os.setEnv/os.unsetEnv API
import os

# os.getEnv returns string (empty if unset)
val = os.getEnv("HOME")
assert(type(val).name == "str")

# os.setEnv sets a variable, os.getEnv reads it back
os.setEnv("ALANG_SPEC_TEST_VAR", "hello")
assert(os.getEnv("ALANG_SPEC_TEST_VAR") == "hello")

# os.unsetEnv removes a variable
os.unsetEnv("ALANG_SPEC_TEST_VAR")
# New SPEC: unset without default returns void (was "")
assert(type(os.getEnv("ALANG_SPEC_TEST_VAR")).name == "void")

# ALANG_PATH may or may not be set, but getEnv should return string
pathVal = os.getEnv("ALANG_PATH")
assert(type(pathVal).name == "str")

<: "PASS: §24 environment variables\n"
