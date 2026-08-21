#!al
import path

# parse
parts = path.parse("/usr/local/bin/al")
assert(parts["root"] == "/")
assert(parts["dir"] == "/usr/local/bin")
assert(parts["base"] == "al")
assert(parts["name"] == "al")
assert(parts["ext"] == "")

parts2 = path.parse("archive.tar.gz")
assert(parts2["base"] == "archive.tar.gz")
assert(parts2["ext"] == ".gz")
assert(parts2["name"] == "archive.tar")

parts3 = path.parse(".bashrc")
assert(parts3["name"] == ".bashrc")
assert(parts3["ext"] == "")

# format (inverse of parse)
assert(path.format({"dir": "/usr/local/bin", "name": "al", "ext": ".al"}) == "/usr/local/bin/al.al")
assert(path.format({"dir": "/usr/local/bin", "base": "al"}) == "/usr/local/bin/al")
assert(path.format({"base": "file.txt"}) == "file.txt")
assert(path.format({"dir": "/usr/local", "name": "al"}) == "/usr/local/al")

# resolve
assert(path.resolve("/usr/local", "../bin") == "/usr/bin")
assert(path.resolve("/usr", "local", "bin") == "/usr/local/bin")

# relative
assert(path.relative("/usr/local/bin", "/usr/local/lib") == "../lib")
assert(path.relative("/usr/local/bin/al", "/usr/local/bin/sh") == "../sh")

<: "test_path_parse_format: ALL PASSED"
