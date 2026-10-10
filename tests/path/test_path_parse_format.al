#!al
import path
import sys

# parse
parts = path.parse("/usr/local/bin/al")
if sys.platform == "windows" {
  # On Windows, / is drive-relative, not absolute root
  assert(parts["base"] == "al")
  assert(parts["name"] == "al")
  assert(parts["ext"] == "")
} else {
  assert(parts["root"] == "/")
  assert(parts["dir"] == "/usr/local/bin")
  assert(parts["base"] == "al")
  assert(parts["name"] == "al")
  assert(parts["ext"] == "")
}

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
if sys.platform == "windows" {
  assert(path.resolve("/usr/local", "../bin").contains("usr/bin"))
  assert(path.resolve("/usr", "local", "bin").contains("usr/local/bin"))
} else {
  assert(path.resolve("/usr/local", "../bin") == "/usr/bin")
  assert(path.resolve("/usr", "local", "bin") == "/usr/local/bin")
}

# relative
if sys.platform == "windows" {
  assert(path.relative("/usr/local/bin", "/usr/local/lib").contains("lib"))
} else {
  assert(path.relative("/usr/local/bin", "/usr/local/lib") == "../lib")
  assert(path.relative("/usr/local/bin/al", "/usr/local/bin/sh") == "../sh")
}

<: "test_path_parse_format: ALL PASSED"
