# SPEC §12.3.9: os new interfaces - uid, gid, chmod, kill, sleep, hostname
# TODO: impl pending - all tests RED until new interfaces are implemented
import os
import sys
import fs

if sys.platform == "windows" {
  tmpBase = os.getEnv("TEMP")
  if tmpBase == "" { tmpBase = "C:\\Windows\\Temp" }
} else {
  tmpBase = "/tmp"
}

# Test 1: os.sleep (alias for time.sleep, seconds unit)
import time
t0 = time.clock()
os.sleep(0.1)  # 100ms (seconds unit, alias of time.sleep)
elapsed = time.clock() - t0
assert(elapsed >= 0.05, "os.sleep(0.1) should take ~0.1s")

# Test 2: os.hostname returns string
name = os.hostname()
assert(type(name).name == "str", "hostname should return str, got: " + type(name).name)
assert(name != "", "hostname should not be empty")

# Test 3: os.uid (POSIX only - Windows throws OSError)
platform = sys.platform
if platform == "linux" || platform == "darwin" {
  uid = os.uid()
  assert(type(uid).name == "int", "uid should return int")
  assert(uid >= 0, "uid should be non-negative")
  
  gid = os.gid()
  assert(type(gid).name == "int")
  assert(gid >= 0)
} else {
  # Windows: uid/gid should throw OSError
  try {
    os.uid()
    assert(false, "uid should throw OSError on Windows")
  } catch e : OSError {
    # expected
  } catch e {
    assert(false, "should throw OSError, got: " + type(e).name)
  }
}

# Test 4: os.chmod (same as fs.chmod, POSIX only)
if sys.platform != "windows" {
  fs.writeFile(tmpBase + "/test_os_chmod.txt", "x")
  os.chmod(tmpBase + "/test_os_chmod.txt", 384)
  info = fs.stat(tmpBase + "/test_os_chmod.txt")
  assert(info.mode > 0)
  os.chmod(tmpBase + "/test_os_chmod.txt", 420)
  fs.removeFile(tmpBase + "/test_os_chmod.txt")
}

# Test 5: os.kill sends signal to process (POSIX)
if platform == "linux" || platform == "darwin" {
  # Send signal 0 to self (just checks if process exists, doesn't actually kill)
  pid = os.pid()
  try {
    os.kill(pid, 0)  # signal 0 = check existence
    assert(true, "kill(self, 0) should succeed - process exists")
  } catch e {
    assert(false, "kill(self, 0) should not throw, got: " + type(e).name)
  }
  
  # Kill non-existent PID throws FileNotFoundError
  try {
    os.kill(999999, 0)
    assert(false, "kill(999999, 0) should throw FileNotFoundError")
  } catch e : FileNotFoundError {
    # expected - ESRCH
  } catch e {
    assert(false, "should throw FileNotFoundError, got: " + type(e).name)
  }
}

# Test 6: os.chmod type mismatch throws TypeError
try {
  os.chmod(42, 420)
  assert(false, "chmod(42, ...) should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

print("test_os_new_interfaces: all tests passed")
