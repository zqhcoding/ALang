# String/bytes-constant lifecycle across the module .alc cache: constants that
# back class field defaults and method literals must stay alive after a
# cache-hit import.
#
# Bug being guarded (root cause): BytecodeCache::Load stabilizes the
# deserialized module codes, but VM::LoadAlcBytecode destroys its local
# vector<Code> copy once registration finishes. The stabilized
# StableVector<string> chunks (and every constant payload pointing into
# them) die with it, while the VM constant pool keeps referencing those
# pointers. The first NewObject converting such a constant reads freed
# memory: under ASan, heap-use-after-free in VM::ConvertConstType called
# from VM::InstNewObject.
#
# The bytes defaults and the method-body bytes literal widen the guard to
# the payload type the str/fstr re-pointing missed: deserialized bytes
# constants are the ones left dangling (empty bytes exercise the
# strlen fallback path of the converters, NUL-embedded bytes the
# length-aware path).
#
# Reproduce (pre-fix behavior):
#   rm -rf tests/cache/.alc
#   ./output/bin/al tests/cache/test_string_const_cache_uaf.al  # fresh: PASS
#   ./output/bin/al tests/cache/test_string_const_cache_uaf.al  # cached: ASan UAF abort
# tests/run.sh --double covers both rounds automatically.
#
# Expected: all asserts pass on fresh AND cached runs.

import string_const_mod

w = string_const_mod.MakeWidget()
assert(w.tag == "widget-default-tag", "field default corrupted: " + w.tag)
assert(w.Describe() == "Widget<widget-default-tag,widget-default-name>",
    "method string constants corrupted: " + w.Describe())
assert(w.MakeLabel("L") == "L:widget-default-tag", "dict string constants corrupted")

# Bytes field defaults: converted by InstNewObject/ConvertConstType at
# construction time - the exact crash path of the downstream report.
assert(w.blob.len == 0, "empty bytes default corrupted")
assert(w.magic.len == 4, "nul-embedded bytes default corrupted")
assert(w.magic[0] == 112, "bytes default payload corrupted (byte 0)")
assert(w.magic[2] == 0, "bytes default payload corrupted (embedded NUL)")
assert(w.MagicPrefix() == 4, "bytes default via method read corrupted")

# Bytes literal inside a method body: converted by InstLoadConst on every
# call - reads the constant pool long after the import finished.
assert(w.Payload() == 13, "method bytes literal corrupted")

w2 = string_const_mod.Widget()
assert(w2.Describe().startsWith("Widget<"), "second construction corrupted")
assert(w2.magic.len == 4, "second construction bytes default corrupted")
print("string const cache uaf: all asserts passed")
