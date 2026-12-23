import fs
import sys
try {
  fs.writeFile(sys.argv[1], "x")
  assert(false, "injected fault must fail the write")
} catch e : OSError {
  assert(str(e.errno) == "28", "injected errno mismatch: " + str(e.errno))
}
fs.writeFile(sys.argv[2], "y")
