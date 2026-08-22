# Test os.uname, os.pid, os.ppid - SPEC 12.3.8
import os

# uname returns dict with all 5 fields
info = os.uname()
assert(type(info).name == "dict")
assert(info.contains("sysname"))
assert(info.contains("nodename"))
assert(info.contains("release"))
assert(info.contains("version"))
assert(info.contains("machine"))

# Field types are all string
assert(type(info["sysname"]).name == "str")
assert(type(info["nodename"]).name == "str")
assert(type(info["release"]).name == "str")
assert(type(info["version"]).name == "str")
assert(type(info["machine"]).name == "str")

# Field values are non-empty
assert(info["sysname"].len > 0)
assert(info["nodename"].len > 0)
assert(info["release"].len > 0)
assert(info["version"].len > 0)
assert(info["machine"].len > 0)

# Common sysname values: Darwin, Linux, Windows
sn = info["sysname"]
assert(sn == "Darwin" || sn == "Linux" || sn == "Windows")

# Common machine values: arm64, x86_64, aarch64, x86, i686
mc = info["machine"]
assert(
    mc == "arm64" || mc == "x86_64" || mc == "aarch64" ||
    mc == "x86" || mc == "i686" || mc == "arm"
)

# uname ignores args (always returns dict)
info2 = os.uname(42)
assert(type(info2).name == "dict")
assert(info2.contains("sysname"))

# pid() returns int > 0
pid = os.pid()
assert(type(pid).name == "int")
assert(pid > 0)

# pid() ignores args
pid2 = os.pid(42)
assert(type(pid2).name == "int")
assert(pid2 > 0)
assert(pid2 == pid)

# ppid() returns int > 0 on POSIX (or -1 on Windows per impl)
ppid = os.ppid()
assert(type(ppid).name == "int")
# On POSIX ppid > 0; on Windows impl returns -1
assert(ppid > 0 || ppid == -1)

# ppid differs from pid
if ppid > 0 {
    assert(ppid != pid)
}

# ppid() ignores args
ppid2 = os.ppid(42)
assert(type(ppid2).name == "int")
assert(ppid2 == ppid)

print("test_os_uname_pid: PASS")
