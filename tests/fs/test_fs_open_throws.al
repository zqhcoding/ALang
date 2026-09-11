# SPEC sec.12.3.6: fs.open throws typed exceptions on failure (was returning void)
# This test is RED until impl is fixed to throw exceptions
import fs

# Test 1: non-existent file in read mode throws FileNotFoundError
try {
  fs.open("/nonexistent_file_xyz123.al", "r")
  assert(false, "should throw FileNotFoundError")
} catch e : FileNotFoundError {
  assert(e.path == "/nonexistent_file_xyz123.al")
} catch e {
  assert(false, "should throw FileNotFoundError, got: " + type(e).name)
}

# Test 2: directory in read mode throws IsADirectoryError
fs.mkDir("/tmp/test_open_dir", existOk=true)
try {
  fs.open("/tmp/test_open_dir", "r")
  assert(false, "should throw IsADirectoryError")
} catch e : IsADirectoryError {
  # expected
} catch e {
  assert(false, "should throw IsADirectoryError, got: " + type(e).name)
}

# Test 3: invalid mode string throws ValueError
fs.writeFile("/tmp/test_open_mode.txt", "x")
try {
  fs.open("/tmp/test_open_mode.txt", "q")
  assert(false, "should throw ValueError for invalid mode")
} catch e : ValueError {
  # expected
} catch e {
  assert(false, "should throw ValueError, got: " + type(e).name)
}

# Test 3b: a mode with trailing junk throws ValueError and must NOT touch the
# target file (a first-character-only check would slip "xy" through as "w")
fs.writeFile("/tmp/test_open_mode_xy.txt", "original")
try {
  fs.open("/tmp/test_open_mode_xy.txt", "xy")
  assert(false, "should throw ValueError for mode with trailing junk")
} catch e : ValueError {
  # expected
} catch e {
  assert(false, "should throw ValueError, got: " + type(e).name)
}
assert(fs.readFile("/tmp/test_open_mode_xy.txt") == "original", "invalid mode must not touch the file")
fs.removeFile("/tmp/test_open_mode_xy.txt")

# Test 4: type mismatch throws TypeError
try {
  fs.open(42, "r")
  assert(false, "should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 5: missing arguments throws TypeError
try {
  fs.open("/tmp/test_open_mode.txt")
  assert(false, "should throw TypeError for missing mode")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 6: x mode throws FileExistsError when file exists
try {
  fs.open("/tmp/test_open_mode.txt", "x")
  assert(false, "should throw FileExistsError")
} catch e : FileExistsError {
  assert(e.path == "/tmp/test_open_mode.txt")
} catch e {
  assert(false, "should throw FileExistsError, got: " + type(e).name)
}

# Test 7: x mode succeeds for non-existent file
if fs.exists("/tmp/test_open_new.txt") { fs.removeFile("/tmp/test_open_new.txt") }
f = fs.open("/tmp/test_open_new.txt", "x")
f.close()
assert(fs.exists("/tmp/test_open_new.txt") == true)
fs.removeFile("/tmp/test_open_new.txt")

print("test_fs_open_throws: all tests passed")
