#!al
import path
import os
import sys

# resolve edge cases
cwd = os.getCwd()
cwdSlash = path.toSlash(cwd)
prefix = cwdSlash.endsWith("/") ? cwdSlash : cwdSlash + "/"
assert(path.resolve("relative/path") == prefix + "relative/path")
assert(path.resolve() == cwdSlash)
if sys.platform == "windows" {
  # On Windows, /absolute is drive-relative, not truly absolute
  assert(path.resolve("/absolute", "relative").contains("absolute/relative"))
  assert(path.resolve("/a/b/c", "../../d").contains("a/d"))
} else {
  assert(path.resolve("/absolute", "relative") == "/absolute/relative")
  assert(path.resolve("/absolute", "../parent") == "/parent")
  assert(path.resolve("/a/b/c", "../../d") == "/a/d")
}

# relative edge cases
assert(path.relative("/a/b/c", "/a/b/c") == ".")
assert(path.relative("/a", "/a/b/c/d") == "b/c/d")
assert(path.relative("/a/b/c/d", "/a") == "../../..")
assert(path.relative("/a/b", "/c/d") == "../../c/d")

# join edge cases (empty component -> ValueError )
assert(path.join("usr") == "usr")
try {
  assert(path.join("usr", "") == "usr/")
  assert(false, "join with empty component should throw ValueError")
} catch e : ValueError {
}
assert(path.join(".", "usr") == "./usr")

# normalize edge cases
assert(path.normalize(".") == ".")
assert(path.normalize("..") == "..")
assert(path.normalize("./usr") == "usr")
assert(path.normalize("/a/b/../c/../../d") == "/d")

<: "test_path_resolve_relative: ALL PASSED"
