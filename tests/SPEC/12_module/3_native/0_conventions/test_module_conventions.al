# SPEC §12.3.0: Module conventions - exception hierarchy, path resolution, coroutine awareness
# Validates cross-cutting module conventions defined in the new SPEC

# Test 1: Exception hierarchy - Error is the root of module errors
# (Users cannot construct Error subclasses, but can catch them by type)
import fs

# FileNotFoundError is a subclass of OSError which is a subclass of Error
try {
  fs.readFile("/nonexistent_file_xyz123.al")
  assert(false, "should throw")
} catch e : FileNotFoundError {
  # Most specific catch works
  assert(true)
} catch e : OSError {
  # Would also catch if FileNotFoundError didn't match first
  assert(false, "FileNotFoundError should be caught before OSError")
}

# Test 2: OSError catches all OSError subclasses
try {
  fs.readFile("/nonexistent_file_xyz123.al")
} catch e : OSError {
  # OSError catches FileNotFoundError (subclass)
  assert(true)
} catch e {
  assert(false, "OSError should catch FileNotFoundError")
}

# Test 3: Path resolution - ~ is expanded by fs functions
import os
import path
home = path.expandUser("~")
assert(path.isAbsolute(home), "expanded ~ should be absolute")

# Test 4: fs.realpath does NOT expand ~ (delegated to path.expandUser)
# realpath("~/file") treats ~ as literal path component
result = fs.realpath("~/test")
# Result should be an absolute path (with ~ treated as literal, resolved against cwd)
assert(path.isAbsolute(result), "realpath should return absolute path")

# Test 5: Boolean check functions don't throw (return bool)
assert(fs.exists("/nonexistent") == false)
assert(fs.isDir("/nonexistent") == false)
assert(fs.isFile("/nonexistent") == false)

# Test 6: Type mismatch throws TypeError (not silent return)
try {
  fs.readFile(42)
  assert(false, "type mismatch should throw TypeError")
} catch e : TypeError {
  assert(true)
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 7: Boolean param (true/false) not treated as int for numeric params
import math
try {
  math.sqrt(true)
  assert(false, "bool should not be treated as int for math functions")
} catch e : TypeError {
  assert(true)
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

print("test_module_conventions: all tests passed")
