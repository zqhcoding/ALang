# Test fs module
import fs

# write then read a file
content = "Hello from A-Lang fs module!"
fs.write_file("/tmp/alang_test_fs.txt", content)
<: fs.read_file("/tmp/alang_test_fs.txt")
<: "\n"

# exists and isfile
<: fs.exists("/tmp/alang_test_fs.txt")
<: "\n"
<: fs.isfile("/tmp/alang_test_fs.txt")
<: "\n"

# file size
<: fs.size("/tmp/alang_test_fs.txt")
<: "\n"

# current working directory
<: fs.cwd()
<: "\n"

# listdir
<: len(fs.listdir("/tmp"))
<: "\n"

# mkdir and isdir
fs.mkdir("/tmp/alang_test_dir")
<: fs.isdir("/tmp/alang_test_dir")
<: "\n"

# cleanup
fs.remove("/tmp/alang_test_fs.txt")
fs.rmdir("/tmp/alang_test_dir")
<: fs.exists("/tmp/alang_test_fs.txt")
<: "\n"