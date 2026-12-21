#!al
# Guard: the native-data Wrap contract (LangVmApi::Wrap/Unwrap/RemoveWrap).
# A binding is keyed by (object, tag): several tags coexist on one object, a
# duplicate (object, tag) pair is LANG_INVALID_ARG, a tag the object does not
# carry reads as LANG_TYPE_ERROR (also the not-this-module's-handle answer),
# RemoveWrap detaches without running finalize, and the finalize runs exactly
# once when the object is collected. Validation rejects flags != 0 and a
# truncated opts struct. Binding on a dict-shaped container (the socket
# handle shape) is accepted.

import api_probe_mod as probe
import gc

obj = probe.wrapNew()
assert(probe.wrapPeek(obj) == 41, "the bound payload is readable through Unwrap")
assert(probe.wrapBump(obj) == 42, "Unwrap hands back the mutable payload")
assert(probe.wrapDoubleBind(obj) == 1, "a duplicate (object, tag) Wrap is LANG_INVALID_ARG")
assert(probe.wrapForeignTagPeek(obj) == 2, "an unbound tag reads LANG_TYPE_ERROR")

before = probe.wrapFinalizeCount()
assert(probe.wrapFree(obj) == 1, "RemoveWrap detaches the explicit-close binding")
obj = void
gc.collect()
assert(probe.wrapFinalizeCount() == before, "a detached binding runs no finalize")

fresh = probe.wrapNew()
assert(probe.wrapPeek(fresh) == 41, "a fresh binding starts at its bound value")
before = probe.wrapFinalizeCount()
fresh = void
gc.collect()
assert(probe.wrapFinalizeCount() == before + 1, "the finalize runs exactly once at collection")

two = probe.wrapNew()
assert(probe.wrapBindSecondTag(two) == 4107, "two tags coexist on one object: 41*100+7")

assert(probe.wrapBadFlags() == 1, "flags != 0 is LANG_INVALID_ARG")
assert(probe.wrapShortOpts() == 1, "a truncated opts struct is LANG_INVALID_ARG")
assert(probe.wrapOnPlainDict() == 0, "dict-shaped containers take bindings too")

<: "PASS native wrap"
