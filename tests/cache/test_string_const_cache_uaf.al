# String-constant lifecycle across the module .alc cache: constants that
# back class field defaults must stay alive after a cache-hit import.
#
# Bug being guarded (root cause): BytecodeCache::Load stabilizes the
# deserialized module codes, but VM::LoadAlcBytecode destroys its local
# vector<Code> copy once registration finishes. The stabilized
# StableVector<string> chunks (and every constant string pointing into
# them) die with it, while the VM constant pool keeps referencing those
# pointers. The first NewObject converting such a constant reads freed
# memory: under ASan, heap-use-after-free in VM::ConvertConstType called
# from VM::InstNewObject.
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

w2 = string_const_mod.Widget()
assert(w2.Describe().startsWith("Widget<"), "second construction corrupted")
print("string const cache uaf: all asserts passed")
