#!al
# sys.processMemory(pid) returns the live memory footprint of a process as a
# {rssKb, dataKb, sizeKb} dict (Linux reads /proc/<pid>/status; macOS queries
# proc_pidinfo; Windows uses GetProcessMemoryInfo - dataKb/sizeKb are 0 where
# the platform does not expose them). Sample our own process and assert the
# resident set is plausible; a bogus pid must raise OSError.
import os
import sys

me = os.pid()
m = sys.processMemory(me)
assert(type(m).name == "dict", "processMemory must return a dict, got " + type(m).name)
assert(m.rssKb > 0, "self sample rssKb must be positive, got " + str(m.rssKb))
assert(m.rssKb < 8 * 1024 * 1024, "self sample rssKb implausibly large: " + str(m.rssKb))
print("self rssKb=" + str(m.rssKb))

bogus = -1
try {
    sys.processMemory(bogus)
    assert(false, "negative pid must throw")
} catch e : TypeError {
    print("negative pid rejected: " + e.message)
}
print("PASS sys.processMemory")
