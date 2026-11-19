#!al
# Positive pins for fs module error paths (the fs error taxonomy + OSError family):
#   - missing files/dirs raise FileNotFoundError carrying .path
#   - reading a directory raises IsADirectoryError
#   - invalid open() mode raises ValueError with the mode echoed
#   - listDir on a missing directory raises FileNotFoundError

import fs

r = ""
try {
  fs.readFile("/nonexistent/xx")
} catch e : FileNotFoundError {
  r = e.path
}
assert(r == "/nonexistent/xx", %"readFile must raise FileNotFoundError with .path, got {r}")

r = ""
try {
  fs.readFile("/tmp")
} catch e : IsADirectoryError {
  r = "is-a-directory"
}
assert(r == "is-a-directory", "readFile on a directory must raise IsADirectoryError")

r = ""
try {
  fs.removeFile("/nonexistent/yy")
} catch e : FileNotFoundError {
  r = "fnf"
}
assert(r == "fnf", "removeFile on missing path must raise FileNotFoundError")

r = ""
try {
  fs.mkDir("/nonexistent_parent_zz/child")
} catch e : FileNotFoundError {
  r = "fnf"
}
assert(r == "fnf", "mkDir without recursive must not create parents silently")

r = ""
try {
  fs.open("/tmp", "r")
} catch e : IsADirectoryError {
  r = "is-a-directory"
}
assert(r == "is-a-directory", "open() on a directory must raise IsADirectoryError")

r = ""
try {
  fs.open("/tmp/opencode/unused_zz", "bogus")
} catch e : ValueError {
  r = e.message
}
assert(r.find("bogus") >= 0, %"open() invalid mode must echo the mode, got {r}")

r = ""
try {
  fs.listDir("/nonexistent/zz")
} catch e : FileNotFoundError {
  r = "fnf"
}
assert(r == "fnf", "listDir on missing directory must raise FileNotFoundError")

<: "PASS: fs error paths"
