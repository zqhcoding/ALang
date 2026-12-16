# Test fs module
import fs
import os
import path
import sys
import time

base = path.dirName(fs.realpath(sys.argv[0])) + "/fs_basic_" + str(time.timeNs())
fs.mkDir(base)
file = base + "/sample.txt"
subdir = base + "/subdir"

# writeFile then readFile
content = "Hello from ALang fs module!"
fs.writeFile(file, content)
assert(fs.readFile(file) == content)
<: fs.readFile(file)
<: "\n"

# exists and isFile
assert(fs.exists(file) && fs.isFile(file))
<: fs.exists(file)
<: "\n"
<: fs.isFile(file)
<: "\n"

# file size
assert(fs.size(file) == content.len)
<: fs.size(file)
<: "\n"

# current working directory (use os.getCwd)
<: os.getCwd()
<: "\n"

# listDir
assert(fs.listDir(base).contains("sample.txt"))
<: len(fs.listDir(base))
<: "\n"

# mkDir and isDir
fs.mkDir(subdir)
assert(fs.isDir(subdir))
<: fs.isDir(subdir)
<: "\n"

# realpath
<: fs.realpath(file)
<: "\n"

# cleanup
fs.removeFile(file)
fs.removeDir(subdir)
assert(!fs.exists(file))
fs.removeDir(base)
<: fs.exists(file)
<: "\n"
