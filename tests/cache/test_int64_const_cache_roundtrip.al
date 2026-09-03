# Bytecode cache round-trip: int64 constants beyond int32 range must survive
# .alc serialization intact.
#
# Bug being guarded (root cause): BytecodeCache::DeserializeConstant read
# ConstType_int with `cons.value.int_ = static_cast<int>(ReadVarintS64(in))`,
# truncating every int64 constant to a sign-extended int32 when bytecode was
# loaded from the .alc cache. 4000000000 became -294967296 (= 4000000000 -
# 2^32). Affected paths: the main program bytecode (main.cc caches and
# reloads it), imported module codes (compiler.cc), and runtime-loaded .alc
# modules (vm.cc). Fresh compiles were always correct, which made the
# corruption look intermittent: the first run after any source edit (fresh
# compile + cache write) passed, every following cache-hit run failed.
#
# Reproduce (pre-fix behavior):
#   rm -rf tests/cache/.alc
#   ./output/bin/al tests/cache/test_int64_const_cache_roundtrip.al  # fresh: PASS
#   ./output/bin/al tests/cache/test_int64_const_cache_roundtrip.al  # cached: FAIL
# `tests/run.sh --double` covers both rounds automatically (Round 1 clears
# and recreates the .alc caches, Round 2 loads bytecode from them).
#
# Assertion design: expected values are computed at runtime
# (4 * unit with unit = 1000000000) instead of written as the literal
# 4000000000 -- that literal is itself truncated in cached bytecode, so
# comparing against it would compare two identically corrupted values and
# always pass. The raw JSON check uses contains("4000000000") because string
# constants are not affected by the int32 truncation.
#
# Expected: all asserts pass on fresh AND cached runs; the JSON written to
# /tmp/al_int64_cache_rt/cap29.json always contains "4000000000".

import fs
import json
import int64_rt_mod

tmp = "/tmp/al_int64_cache_rt"
unit = 1000000000
BIG = 4 * unit
NEG = -(5 * unit)

if fs.exists(tmp) {
  fs.removeTree(tmp)
}
fs.mkDir(tmp, recursive=true)

# 1. Plain assignment of an int64 constant.
x = 4000000000
assert(x == BIG, "plain int64 constant corrupted in cached bytecode: " + str(x))

# 2. Negative int64 constant (zigzag negative path of the varint coder).
neg = -5000000000
assert(neg == NEG, "negative int64 constant corrupted: " + str(neg))

# 3. Default-argument constants (argDefaults use the same
#    SerializeConstant/DeserializeConstant path).
function DefVal(a = 4000000000) {
  return a
}
assert(DefVal() == BIG, "default-arg int64 constant corrupted: " + str(DefVal()))

# 4. Imported-module constants (module .alc cache path).
assert(int64_rt_mod.MOD_BIG == BIG, "module int64 constant corrupted: " + str(int64_rt_mod.MOD_BIG))
assert(int64_rt_mod.MOD_NEG == NEG, "module negative constant corrupted: " + str(int64_rt_mod.MOD_NEG))
assert(int64_rt_mod.GetBig() == BIG, "module function int64 constant corrupted")
assert(int64_rt_mod.GetDefault() == BIG, "module default-arg int64 constant corrupted")

# 5. Dict literal with the big constant, json round-trip, in a loop -- the
#    original workload shape (session cap-seeding with CJK payloads).
i = 0
while i < 30 {
  fid = %"cap{i}"
  data = {"id": fid, "version": 2, "time": {"created": 4000000000, "updated": 4000000000 + i}, "note": "备注-测试", "cwd": "/tmp", "messageCount": 1}
  fs.writeFile(tmp + "/" + fid + ".json", json.stringify(data))
  i = i + 1
}

# 6. Failed json.parse must throw, not corrupt state (workload feature).
threw = false
try {
  json.parse("{not valid json")
} catch e {
  threw = true
}
assert(threw, "corrupt json.parse should throw")

# 7. Read back: raw bytes and parsed values must carry the full constant.
raw = fs.readFile(tmp + "/cap29.json")
assert(raw.contains("4000000000"), "written JSON lost int64 constant: " + raw)
assert(!raw.contains("-294967296"), "written JSON contains int32-truncated value: " + raw)
back = json.parse(raw)
assert(back["time"]["created"] == BIG, "parsed created corrupted: " + str(back["time"]["created"]))
assert(back["time"]["updated"] == BIG + 29, "parsed updated corrupted: " + str(back["time"]["updated"]))

# 8. Mixed-dir scan and cleanup (workload features kept).
fs.writeFile(tmp + "/plain_file", "not a dir")
fs.mkDir(tmp + "/sub", recursive=true)
assert(fs.listDir(tmp).len == 32, "mixed dir scan count mismatch")
fs.removeTree(tmp + "/sub")
fs.removeTree(tmp)

<: "INT64-CONST-CACHE-ROUNDTRIP: OK"
