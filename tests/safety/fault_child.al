#!al
import fs
import sys
path = sys.argv[1]
try {
    fs.writeFile(path, "first")
    assert(false, "injected write should fail")
} catch e : OSError {
    assert(e.errno == 28, "injected errno mismatch: " + str(e.errno))
}
fs.writeFile(path, "second")
assert(fs.readFile(path) == "second", "second write must succeed normally")
