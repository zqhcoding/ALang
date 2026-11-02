#!al
# SPEC 17: CLI Options -- sys.argv and sys.opts
# Validates that sys.argv and sys.opts correctly parse command-line arguments
import sys

# sys.version is a string
assert(type(sys.version).name == "str")
assert(sys.version == "v0.1")

# sys.platform is "linux", "darwin" or "windows"
assert(sys.platform == "linux" || sys.platform == "darwin" || sys.platform == "windows")

# sys.argv is a list with at least the script filename
assert(type(sys.argv).name == "list" || type(sys.argv).name == "object")
assert(sys.argv.len >= 1)

# sys.opts is a dict
assert(type(sys.opts).name == "dict" || type(sys.opts).name == "object")

<: "PASS: §17 CLI options (sys.argv/sys.opts)\n"
