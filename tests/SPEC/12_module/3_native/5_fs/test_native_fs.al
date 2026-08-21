#!al
import fs
import os
assert(type(fs).name == "object")
assert(os.getCwd() != void)
assert(fs.realpath("/tmp") != void)
path = "/tmp/alang_spec_fs_test.txt"
content = "hello spec"
ok = fs.writeFile(path, content)
assert(ok == true)
assert(fs.exists(path) == true)
readback = fs.readFile(path)
assert(readback == content)
assert(fs.isFile(path) == true)
assert(fs.size(path) == len(content))
fs.remove(path)
assert(fs.exists(path) == false)
