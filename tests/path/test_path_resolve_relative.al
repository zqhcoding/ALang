#!al
import path
import os

# resolve edge cases
cwd = os.getCwd()
assert(path.resolve("relative/path") == cwd + "/relative/path")
assert(path.resolve() == cwd)
assert(path.resolve("/absolute", "relative") == "/absolute/relative")
assert(path.resolve("/absolute", "../parent") == "/parent")
assert(path.resolve("/a/b/c", "../../d") == "/a/d")

# relative edge cases
assert(path.relative("/a/b/c", "/a/b/c") == ".")
assert(path.relative("/a", "/a/b/c/d") == "b/c/d")
assert(path.relative("/a/b/c/d", "/a") == "../../..")
assert(path.relative("/a/b", "/c/d") == "../../c/d")

# join edge cases
assert(path.join("usr") == "usr")
assert(path.join("usr", "") == "usr/")
assert(path.join(".", "usr") == "./usr")

# normalize edge cases
assert(path.normalize(".") == ".")
assert(path.normalize("..") == "..")
assert(path.normalize("./usr") == "usr")
assert(path.normalize("/a/b/../c/../../d") == "/d")

<: "test_path_resolve_relative: ALL PASSED"
