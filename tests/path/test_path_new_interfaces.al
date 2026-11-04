# SPEC section 12.3.7: path new interfaces - commonPath, sameFile, isLink; section 12.3.6 fs.scanDir
# TODO: impl pending - new interface tests RED
import path
import fs

# Test 1: path.commonPath returns longest common prefix
result = path.commonPath("/usr/local/bin", "/usr/local/lib", "/usr/local/share")
assert(result == "/usr/local", "commonPath should be '/usr/local', got: " + result)

# Test 2: path.commonPath with no common prefix
result = path.commonPath("/a/b", "/c/d")
assert(result == "", "no common prefix should return empty, got: " + result)

# Test 3: path.commonPath with one prefix of another
result = path.commonPath("/usr/local", "/usr/local/bin")
assert(result == "/usr/local", "prefix case, got: " + result)

# Test 4: path.sameFile lexical comparison
assert(path.sameFile("/usr/local/bin", "/usr/local/bin/../bin") == true,
       "sameFile should normalize .. for comparison")
assert(path.sameFile("/usr/local/bin", "/usr/local/lib") == false,
       "different paths should return false")

# Test 5: path.isLink lexical check (POSIX always false, Windows checks .lnk)
# On POSIX, isLink returns false for all paths (no lexical indicator)
assert(path.isLink("/usr/local/bin") == false, "path.isLink should be false on POSIX")
assert(path.isLink("regular_file.txt") == false)
# Windows: path.isLink("shortcut.lnk") would return true

# Test 6: path.sep is a string of length 1
assert(type(path.sep).name == "str")
assert(path.sep.len == 1)

# Test 7: path.delimiter is a string
assert(type(path.delimiter).name == "str")
assert(path.delimiter.len == 1)

# Test 8: path.join variadic
assert(path.join("a", "b", "c") == "a" + path.sep + "b" + path.sep + "c")

# Test 9: path.join with absolute in middle resets
result = path.join("a", "/b", "c")
assert(result == "/b" + path.sep + "c", "absolute in middle should reset, got: " + result)

# Test 10: path.normalize collapses . and ..
assert(path.normalize("a/./b/../c") == "a" + path.sep + "c")

# Test 11: path.resolve without args returns cwd
result = path.resolve()
assert(path.isAbsolute(result), "resolve() should return absolute cwd")

# Test 12: path.parse returns dict with root/dir/base/name/ext
parts = path.parse("/usr/local/bin/al")
assert(parts["dir"] == "/usr/local/bin")
assert(parts["base"] == "al")
assert(parts["name"] == "al")
assert(parts["ext"] == "")

# Test 13: path.format from parse (round-trip)
original = "/usr/local/bin/al.al"
parts = path.parse(original)
result = path.format(parts)
# Should reconstruct similar path
assert(result.contains("al.al"), "format should reconstruct filename with ext")

# Test 14: path.expandUser expands ~
home = path.expandUser("~")
assert(home != "~", "expandUser should expand ~ to home dir")
assert(path.isAbsolute(home), "expanded ~ should be absolute")

# Test 15: path.expandUser does NOT expand ~ in middle
result = path.expandUser("/usr/~user/file")
assert(result == "/usr/~user/file", "~ in middle should not be expanded, got: " + result)

print("test_path_new_interfaces: all tests passed")
