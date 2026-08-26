# Test fs module
import fs
import os

# writeFile then readFile
content = "Hello from A-Lang fs module!"
fs.writeFile("/tmp/alang_test_fs.txt", content)
<: fs.readFile("/tmp/alang_test_fs.txt")
<: "\n"

# exists and isFile
<: fs.exists("/tmp/alang_test_fs.txt")
<: "\n"
<: fs.isFile("/tmp/alang_test_fs.txt")
<: "\n"

# file size
<: fs.size("/tmp/alang_test_fs.txt")
<: "\n"

# current working directory (use os.getCwd)
<: os.getCwd()
<: "\n"

# listDir
<: len(fs.listDir("/tmp"))
<: "\n"

# mkDir and isDir
if fs.exists("/tmp/alang_test_dir") { fs.removeDir("/tmp/alang_test_dir") }
fs.mkDir("/tmp/alang_test_dir")
<: fs.isDir("/tmp/alang_test_dir")
<: "\n"

# realpath
<: fs.realpath("/tmp/alang_test_fs.txt")
<: "\n"

# cleanup
fs.removeFile("/tmp/alang_test_fs.txt")
fs.removeDir("/tmp/alang_test_dir")
<: fs.exists("/tmp/alang_test_fs.txt")
<: "\n"