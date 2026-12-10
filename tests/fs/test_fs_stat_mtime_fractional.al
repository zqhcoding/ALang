# fs.stat mtime precision: the specification promises fractional Unix
# seconds, so a freshly written file's mtime carries the sub-second part and
# two writes a fraction of a second apart get different mtime values. The
# runtime reads the nanoseconds from st_mtim.tv_nsec (or the platform
# equivalent) and from the Win32 file times on Windows.
import fs
import os
import sys
import time

tmpDir = void

if sys.platform == "windows" {
  tmpDir = os.getEnv("TEMP")
  if tmpDir == "" { tmpDir = "C:\\Windows\\Temp" }
} else {
  tmpDir = "/tmp"
}

path = tmpDir + "/alang_stat_mtime_fractional.txt"
fs.writeFile(path, "a")
first = fs.stat(path)["mtime"]
time.sleep(0.2)
fs.writeFile(path, "b")
second = fs.stat(path)["mtime"]

assert(first != int(first) || second != int(second), "fs.stat mtime must carry a fractional second part")
assert(first != second, "two writes 200 ms apart must get different mtimes")

fs.removeFile(path)
print("fs.stat mtime precision ok")
