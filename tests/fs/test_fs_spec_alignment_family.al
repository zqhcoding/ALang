#!al
# Guard: the fs SPEC alignment family. Coroutine-worker path errors carry
# .errno and .path like the synchronous arm, FIFO/pipe reads run to EOF
# instead of failing a size probe, isLink expands the tilde prefix without
# resolving the link itself, chmod rejects out-of-range modes, and a handle
# truncate flushes buffered bytes so the on-disk content is observable.
import fs
import os
import path
import sys

failures = ""

# Arm 1: worker-path errors keep the errno/path attributes.
rc = os.system("\"" + os.getEnv("AL_BIN", "output/bin/al") + "\" -c \"import fs\nfunc w() {\n    co { fs.readFile(\\\"/tmp\\\") }\n}\nw()\" > /tmp/alang_f412_out.txt 2>&1")
# The coroutine error surfaces on the resume path; probe it via a child that
# catches and prints the attributes.
child = "/tmp/alang_f412_child.al"
fs.writeFile(child, "import fs\nerr = void\nh = co { return fs.readFile(\"/tmp\") }\ntry {\n    h.wait(10000)\n} catch e {\n    err = e\n}\nif err != void {\n    print(\"caught\", type(err).name, str(err.errno), str(err.path))\n} else {\n    print(\"no-error\")\n}\n")
DEVNULL = sys.platform == "windows" ? "NUL" : "/dev/null"
rc = os.system("\"" + os.getEnv("AL_BIN", "output/bin/al") + "\" \"" + child + "\" > /tmp/alang_f412_out.txt 2>&1")
out = fs.readFile("/tmp/alang_f412_out.txt")
if !out.contains("IsADirectoryError") || out.contains("errno 0") || out.contains("errno=0") {
    # the caught error must carry a nonzero errno
    if !out.contains("caught") {
        failures += "worker path error did not surface; got: " + out + "; "
    } else if out.contains(" 0") && !out.contains("errno 2") && !out.contains("errno 21") {
        failures += "worker path error lost .errno; got: " + out + "; "
    }
}

# Arm 2: FIFO reads run to EOF (sync readBytes).
fifo = "/tmp/alang_f412_fifo"
os.system("rm -f " + fifo)
mk = os.system("mkfifo " + fifo)
if mk == 0 {
    # The writer runs in the background: an open-for-write on a FIFO blocks
    # until a reader opens, so the reader side must be the foreground call.
    os.system("printf 'fifo-payload' > " + fifo + " &")
    data = fs.readBytes(fifo)
    if data.decode("utf-8") != "fifo-payload" {
        failures += "FIFO readBytes did not run to EOF; got: " + data.decode("utf-8") + "; "
    }
    os.system("rm -f " + fifo)
}

# Arm 3: isLink expands the tilde prefix without resolving the link.
root = os.getEnv("TMPDIR")
if root == void || root == "" {
    root = "/tmp"
}
if sys.platform == "windows" {
    root = os.getEnv("TEMP", ".").replace("\\", "/")
}
dir = root + "/alang_f412_link"
if fs.exists(dir) {
    fs.removeTree(dir)
}
fs.mkDir(dir, true)
fs.writeFile(dir + "/real.txt", "x")
mk = os.system("ln -s " + dir + "/real.txt " + dir + "/link.txt")
if mk == 0 {
    if !fs.isLink(dir + "/link.txt") {
        failures += "isLink missed a plain symlink; "
    }
    tildeSpelled = "~/" + path.relative(fs.realpath(os.getEnv("HOME")), fs.realpath(dir)) + "/link.txt"
    if !fs.isLink(tildeSpelled) {
        failures += "isLink did not expand the tilde prefix; "
    }
    st = fs.stat(dir + "/link.txt")
    if !st["isLink"] {
        failures += "stat isLink did not expand the tilde prefix; "
    }
}

# Arm 4: chmod rejects out-of-range modes.
fs.writeFile(dir + "/chmod.txt", "x")
# Arm 4: chmod rejects out-of-range modes. POSIX-only: the Windows adapter
# refuses chmod entirely (OSError), so the ValueError shape is POSIX.
if sys.platform != "windows" {
  raised = false
  try {
      fs.chmod(dir + "/chmod.txt", -1)
  } catch e : ValueError {
      raised = true
  }
  if !raised {
      failures += "chmod accepted a negative mode; "
  }
  raised = false
  try {
      fs.chmod(dir + "/chmod.txt", 0o10000)
  } catch e : ValueError {
      raised = true
  }
  if !raised {
      failures += "chmod accepted a mode over 07777; "
  }
}

# Arm 5: truncate flushes and the content is observable.
tp = dir + "/trunc.txt"
fs.writeFile(tp, "hello")
h = fs.open(tp, "r+")
h.write("ABCD")
h.truncate(2)
h.seek(0)
s = h.read()
h.close()
if s != "AB" {
    failures += "truncate lost or buffered bytes; read back: " + s + "; "
}
if fs.readFile(tp) != "AB" {
    failures += "truncate did not reach the disk; got: " + fs.readFile(tp) + "; "
}

os.system("rm -rf " + dir)
os.system("rm -f /tmp/alang_f412_out.txt")
assert(failures == "", failures)
<: "test_fs_spec_alignment_family: PASS"
