# Pin: every built-in exception class of the hierarchy (SPEC 27) is
# user-constructible with the same shape as the root Exception class, and
# typed catch filters match constructed exceptions through the same MRO
# table the runtime-raised errors use (SPEC 18.1.4/18.1.5).

# Construction: className, message, default message.
te = TimeoutError("took too long")
assert(type(te).name == "TimeoutError", "constructed type name: " + type(te).name)
assert(te.className == "TimeoutError", "constructed className: " + te.className)
assert(te.message == "took too long", "constructed message: " + te.message)
te0 = TimeoutError()
assert(te0.message == "TimeoutError", "default message: " + te0.message)

# Throw + exact typed catch.
try {
  throw FileNotFoundError("no such file")
} catch err : FileNotFoundError {
  assert(err.message == "no such file", "typed catch message: " + err.message)
} catch err {
  assert(false, "exact typed catch missed, got " + type(err).name)
}

# Throw + MRO catch through intermediate classes.
try {
  throw ValueError("bad value")
} catch err : Exception {
  assert(type(err).name == "ValueError", "MRO via Exception: " + type(err).name)
}
try {
  throw DnsError("resolver down")
} catch err : OSError {
  assert(type(err).name == "DnsError", "MRO via OSError: " + type(err).name)
}
try {
  throw BrokenPipeError("pipe closed")
} catch err : ConnectionError {
  assert(type(err).name == "BrokenPipeError", "MRO via ConnectionError: " + type(err).name)
}

# A constructed error does NOT match an unrelated filter.
fell = false
try {
  throw ValueError("nope")
} catch err : TypeError {
  fell = true
} catch err {
  fell = false
}
assert(!fell, "ValueError must not match a TypeError filter")

# Rethrow preserves the class (bare rethrow contract).
saw = ""
try {
  try {
    throw OSError("rethrow me")
  } catch e {
    throw
  }
} catch e2 : OSError {
  saw = type(e2).name
} catch e2 {
  saw = "generic:" + type(e2).name
}
assert(saw == "OSError", "bare rethrow preserved: " + saw)

# Coroutine fault contract: a constructed typed error crossing .result
# surfaces with its class intact in the wrap.
h = co function() {
  throw TimeoutError("coro-timeout")
}
gotClass = ""
try {
  h.result
} catch e {
  gotClass = type(e).name
}
assert(gotClass == "TimeoutError", "coro wrap class: " + gotClass)

print("PASS typed exception constructors")
