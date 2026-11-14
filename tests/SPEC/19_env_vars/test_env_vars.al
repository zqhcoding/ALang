#!al
# SPEC 18: Environment Variables
# Validates os.getEnv/os.setEnv/os.unsetEnv API
import os

# os.getEnv returns string (empty if unset)
val = os.getEnv("HOME")
assert(type(val).name == "str")

# os.setEnv sets a variable, os.getEnv reads it back
os.setEnv("AL_SPEC_TEST_VAR", "hello")
assert(os.getEnv("AL_SPEC_TEST_VAR") == "hello")

# os.unsetEnv removes a variable
os.unsetEnv("AL_SPEC_TEST_VAR")
# New SPEC: unset without default returns void (was "")
assert(type(os.getEnv("AL_SPEC_TEST_VAR")).name == "void")

# AL_MODULE_PATH may or may not be set, but getEnv should return string
pathVal = os.getEnv("AL_MODULE_PATH")
assert(type(pathVal).name == "str")

<: "PASS: §18 environment variables\n"
