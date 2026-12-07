#!al
# logging level validation: an unresolved level must fail at the setLevel
# call (TypeError), never store silently - an invalid level stored on a
# logger or handler breaks every isEnabledFor comparison and the whole
# logger chain drops records without a diagnostic. Registered custom names
# (addLevelName) resolve through the same path, and a re-run basicConfig
# closes the outgoing handler set.
import logging

# --- unknown level name strings are a TypeError ---
l1 = logging.getLogger("val_unknown")
try {
    l1.setLevel("BOGUS")
    assert(false, "unknown level string should throw TypeError")
} catch e : TypeError {
    assert(e.message.contains("BOGUS"))
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

# --- void and non-int levels are a TypeError ---
l2 = logging.getLogger("val_void")
try {
    l2.setLevel(void)
    assert(false, "void level should throw TypeError")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}
try {
    l2.setLevel(30.5)
    assert(false, "float level should throw TypeError")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}
# a rejected setLevel must not have touched the level
assert(l2.level == logging.NOTSET, "failed setLevel must leave the level untouched")

# --- handler.setLevel runs the same validation ---
h = logging.StreamHandler()
try {
    h.setLevel("NOPE")
    assert(false, "unknown handler level should throw TypeError")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

# --- registered custom names resolve by name and by number ---
logging.addLevelName(25, "TRACE")
l3 = logging.getLogger("val_custom")
l3.setLevel("TRACE")
assert(l3.level == 25, "registered name must resolve to its number")
assert(logging.getLevelName(25) == "TRACE")
assert(l3.isEnabledFor(25), "level >= effective must pass")
assert(!l3.isEnabledFor(20), "level < effective must fail")
l3.setLevel(25)
assert(l3.level == 25)

# --- built-in name spellings still resolve (exact case, like CPython) ---
l4 = logging.getLogger("val_builtin")
l4.setLevel("CRITICAL")
assert(l4.level == logging.CRITICAL)
try {
    l4.setLevel("debug")
    assert(false, "level names resolve case-sensitively; lowercase must throw")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}

# --- basicConfig replaces the root handler set and closes the old one ---
logging.basicConfig(level=logging.INFO, stream="stderr")
root = logging.getLogger("")
assert(root.handlers().len == 1, "basicConfig must install exactly one handler")
logging.basicConfig(level=logging.INFO, stream="stderr")
assert(root.handlers().len == 1, "a second basicConfig replaces, not appends")
# records still flow after the reconfiguration
root.info("after reconfig")
logging.shutdown()

print("test_level_validation: PASS")
