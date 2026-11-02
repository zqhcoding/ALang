# SPEC 8.3: Exception hierarchy - validate all exception classes exist as catch types
# Tests that Error subclasses are throwable by VM/module code and catchable

import fs
import math
import json
import re

# Test 1: TypeError - wrong arg type
try {
  fs.readFile(42)
  assert(false, "should throw TypeError")
} catch e : TypeError {
  assert(true, "TypeError caught")
}

# Test 2: ValueError - invalid arg value
try {
  fs.open("/tmp/x", "q")  # invalid mode string
  assert(false, "should throw ValueError")
} catch e : ValueError {
  assert(true, "ValueError caught")
}

# Test 3: FileNotFoundError
try {
  fs.readFile("/nonexistent_xyz_123")
  assert(false, "should throw FileNotFoundError")
} catch e : FileNotFoundError {
  assert(e.path == "/nonexistent_xyz_123", "path attribute should be set")
}

# Test 4: IsADirectoryError
import os
fs.mkDir("/tmp/test_isdir_error", existOk=true)
try {
  fs.readFile("/tmp/test_isdir_error")
  assert(false, "should throw IsADirectoryError")
} catch e : IsADirectoryError {
  assert(true)
}
fs.removeDir("/tmp/test_isdir_error")

# Test 5: FileExistsError (fs.open with "x" mode on existing file)
fs.writeFile("/tmp/test_exists_error.txt", "x")
try {
  fs.open("/tmp/test_exists_error.txt", "x")
  assert(false, "should throw FileExistsError")
} catch e : FileExistsError {
  assert(true)
}
fs.removeFile("/tmp/test_exists_error.txt")

# Test 6: DomainError (math domain error)
try {
  math.sqrt(-1)
  assert(false, "should throw DomainError")
} catch e : DomainError {
  assert(true, "DomainError caught")
}

# Test 7: ArithmeticError catches DomainError (subclass)
try {
  math.sqrt(-1)
} catch e : ArithmeticError {
  assert(true, "ArithmeticError catches DomainError")
}

# Test 8: JSONDecodeError
try {
  json.parse("{invalid")
  assert(false, "should throw JSONDecodeError")
} catch e : JSONDecodeError {
  assert(e.position >= 0, "position should be set")
  assert(e.doc != "", "doc should be set")
}

# Test 9: ParseError catches JSONDecodeError (subclass)
try {
  json.parse("{invalid")
} catch e : ParseError {
  assert(true, "ParseError catches JSONDecodeError")
}

# Test 10: RegexError
try {
  re.compile("(unclosed")
  assert(false, "should throw RegexError")
} catch e : RegexError {
  assert(e.pattern == "(unclosed")
  assert(e.position >= 0)
}

# Test 11: ParseError catches RegexError (subclass)
try {
  re.compile("(unclosed")
} catch e : ParseError {
  assert(true, "ParseError catches RegexError")
}

# Test 12: Exception catches arithmetic errors (ArithmeticError hangs off
# Exception, not Error — Error is the module-error root)
try {
  math.sqrt(-1)
} catch e : Exception {
  assert(type(e).name == "DomainError", "expected DomainError, got: " + type(e).name)
}

# Test 13: catch e (no type) catches everything including user throws
try {
  throw "user string"
} catch e {
  assert(e == "user string")
}

# Test 14: AssertionError from assert(false)
try {
  assert(false, "test assertion failure")
} catch e : AssertionError {
  assert(e.message.contains("test assertion failure"))
}

print("test_exception_hierarchy: all tests passed")
