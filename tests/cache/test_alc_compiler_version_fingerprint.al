#!al
# Guard: caches carrying a foreign compiler fingerprint are rejected and
# recompiled instead of executed. The .alc header binds a compiler build
# fingerprint (opcode table + a content hash of the bytecode-producing
# sources); bytecode written by an older compiler must never run, because
# its instruction shapes may not match what the current compiler emits. This guard corrupts the
# fingerprint bytes of a live cache and asserts the program still runs
# correctly from a clean recompile, and that the cache gets rewritten with
# the current fingerprint.
import os
import fs
import codec
import sys

ALBIN = void

if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
}

SCRATCH = "/tmp/alang_cache_fingerprint_guard"
if fs.exists(SCRATCH) {
    fs.removeTree(SCRATCH)
}
fs.mkDir(SCRATCH)
fs.writeFile(SCRATCH + "/child.al", "t = 0\nfor i : range(100) {\n  t += i\n}\n<: \"sum=\" + str(t)\n")

failures = ""

runChild = func() {
    cmd = "\"" + ALBIN + "\" \"" + SCRATCH + "/child.al\" 2>&1"
    return os.popen(cmd, "r")
}

# First run compiles and populates the cache.
out = runChild()
if !out.contains("sum=4950") {
    failures += "first run wrong output; got: " + out + "; "
}

cacheDir = SCRATCH + "/.alc"
caches = []
for entry : fs.walk(cacheDir) {
    # walk yields [dirPath, dirNames, fileNames]; file names are bare and
    # need the directory prefix joined.
    for fileName : entry[2] {
        filePath = entry[0] + "/" + fileName
        if filePath.endsWith(".alc") {
            caches.append(filePath)
        }
    }
}
if caches.len == 0 {
    failures += "no .alc cache created under " + cacheDir + "; "
}

# Corrupt the build fingerprint bytes (header offset 8, 8 bytes wide) in
# every cache. A cache whose fingerprint does not match the running
# compiler must be treated as stale. The original byte values are kept so
# the rewrite check can compare against them.
poisonedByte = {}
for path : caches {
    data = fs.readBytes(path)
    assert(data.len > 16, "cache too small to hold a header")
    # The corrupted value: a recompile must replace it with the current
    # compiler fingerprint, so byte 8 must no longer read as poisoned.
    poisonedByte[path] = (data[8] + 1) % 256
    mutated = data[0:8]
    for i : range(8) {
        mutated = mutated + codec.encode(chr((data[8 + i] + 1) % 256), "latin-1")
    }
    fs.writeBytes(path, mutated + data[16:])
}

# Second run: the stale fingerprint must reject the cache and recompile
# from source; the program output stays correct.
out = runChild()
if !out.contains("sum=4950") {
    failures += "stale-fingerprint run wrong output; got: " + out + "; "
}

# The rewrite replaces the corrupted fingerprint: byte 8 of every cache is
# no longer the poisoned value (it holds the current compiler fingerprint).
for path : caches {
    if fs.readBytes(path)[8] == poisonedByte[path] {
        failures += "cache still carries the corrupted fingerprint byte: " + path + "; "
    }
}

fs.removeTree(SCRATCH)

assert(failures == "", failures)
<: "test_alc_compiler_version_fingerprint: PASS"
