# Test sys module attributes - SPEC 12.3.11
import sys

# sys.version is a non-empty string
assert(type(sys.version).name == "str")
assert(sys.version.len > 0)
# Currently "v0.1"
assert(sys.version == "v0.1")

# sys.platform is a non-empty string
assert(type(sys.platform).name == "str")
assert(sys.platform.len > 0)
# Common platform values: linux, windows
assert(sys.platform == "linux" || sys.platform == "darwin" || sys.platform == "windows")

# sys.argv is a list
assert(type(sys.argv).name == "list")
# argv[0] should be the script file name (non-empty)
assert(sys.argv.len >= 1)
argv0 = sys.argv[0]
assert(type(argv0).name == "str")
assert(argv0.len > 0)
# The script name should reference this test file
assert(argv0.contains("test_sys_attrs"))

# sys.opts is a dict
assert(type(sys.opts).name == "dict")

# Attributes are accessed as values, not called as functions
# Verify they don't change between accesses
v1 = sys.version
v2 = sys.version
assert(v1 == v2)

p1 = sys.platform
p2 = sys.platform
assert(p1 == p2)

print("test_sys_attrs: PASS")
