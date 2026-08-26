#!al
import fs
import os
assert(type(fs).name == "object")
assert(os.getCwd() != void)
assert(fs.realpath("/tmp") != void)
path = "/tmp/alang_spec_fs_test.txt"
content = "hello spec"
# New SPEC: writeFile returns void, throws on error
fs.writeFile(path, content)
assert(fs.exists(path))
readback = fs.readFile(path)
assert(readback == content)
assert(fs.isFile(path))
assert(fs.size(path) == len(content))
fs.removeFile(path)
assert(!fs.exists(path))
