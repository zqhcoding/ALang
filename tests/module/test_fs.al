# Test fs module
import fs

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

# current working directory
<: fs.cwd()
<: "\n"

# listDir
<: len(fs.listDir("/tmp"))
<: "\n"

# mkdir and isDir
fs.mkdir("/tmp/alang_test_dir")
<: fs.isDir("/tmp/alang_test_dir")
<: "\n"

# cleanup
fs.remove("/tmp/alang_test_fs.txt")
fs.rmDir("/tmp/alang_test_dir")
<: fs.exists("/tmp/alang_test_fs.txt")
<: "\n"