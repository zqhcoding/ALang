#!al
# Guard: the os process-I/O NUL contract. Byte channels carry NUL bytes
# verbatim (popenBytes, spawn readBytes), text channels refuse NUL-bearing
# output with ValueError instead of silently truncating, and NUL-bearing
# parameters (system command, setEnv value, spawn argv element) refuse with
# ValueError - exec-side consumers are C strings, so such an argument would
# silently execute a truncated form.
import fs
import os
import sys

if sys.platform == "windows" {
    <: "SKIP: the NUL process-I/O fixture is POSIX-only\n"
    exit(0)
}

fs.writeBytes("/tmp/alang_os_nul.bin", b"a\x00b")

# 1) popenBytes: raw bytes keep the NUL (the child streams the file as-is).
r = os.popenBytes("cat /tmp/alang_os_nul.bin")
assert(r.len == 3 && r[0] == 97 && r[1] == 0 && r[2] == 98,
       %"popenBytes must carry the NUL verbatim, got " + str(r.len) + " bytes")

# 2) popen (text): NUL-bearing output refuses with ValueError.
threw = false
try {
  os.popen("cat /tmp/alang_os_nul.bin")
} catch e : ValueError {
  threw = true
}
assert(threw, "popen must refuse NUL-bearing output with ValueError")

# 3) NUL-free text output still works.
r3 = os.popen("echo hello")
assert(r3.find("hello") == 0, %"NUL-free text output must be unchanged, got: {r3}")

# 4) Parameter side: NUL-bearing arguments refuse.
threw = false
try {
  os.system("echo a\x00b")
} catch e : ValueError {
  threw = true
}
assert(threw, "system must refuse a NUL-bearing command")
threw = false
try {
  os.setEnv("ALANG_OS_NUL_PROBE", "v\x00x")
} catch e : ValueError {
  threw = true
}
assert(threw, "setEnv must refuse a NUL-bearing value")
threw = false
try {
  os.spawn(["echo", "a\x00b"])
} catch e : ValueError {
  threw = true
}
assert(threw, "spawn must refuse a NUL-bearing argv element")

# 5) spawn readBytes: NULs from the child's stdout survive the drain.
p = os.spawn(["cat", "/tmp/alang_os_nul.bin"])
out = b""
deadline = 0
while out.len < 3 && deadline < 50 {
  chunk = p.readBytes()
  if chunk.len > 0 {
    out = out + chunk
  }
  os.sleep(0.02)
  deadline += 1
}
p.wait()
assert(out.len == 3 && out[0] == 97 && out[1] == 0 && out[2] == 98,
       %"spawn readBytes must carry the NUL verbatim, got " + str(out.len) + " bytes")

fs.removeFile("/tmp/alang_os_nul.bin")

<: "PASS: os NUL process I/O"
