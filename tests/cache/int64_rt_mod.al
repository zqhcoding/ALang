#!al
# Companion module for test_int64_const_cache_roundtrip.al.
#
# Guards the imported-MODULE bytecode cache path (compiler.cc loads module
# codes from .alc on cache-hit imports). Before the fix,
# BytecodeCache::DeserializeConstant truncated ConstType_int with
# static_cast<int>(), so these int64 constants were corrupted to
# sign-extended int32 values (4000000000 -> -294967296) on every run whose
# module bytecode came from the .alc cache.

MOD_BIG = 4000000000
MOD_NEG = -5000000000

function GetBig() {
  return 4000000000
}

function GetDefault(a = 4000000000) {
  return a
}
