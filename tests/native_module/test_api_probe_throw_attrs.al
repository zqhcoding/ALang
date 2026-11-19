#!al
# Positive pins for the native-module error contract (SPEC 22.10 + 27.5.13):
#   - ThrowError raises a catchable RuntimeError carrying the ALang call-site
#     location (filename/lineno/colStart/colLen)
#   - ThrowTypedError raises a catchable exception whose className supports
#     MRO-based typed catch matching
#   - ThrowTypedErrorEx carries INT/FLOAT/STRING extension attributes readable
#     as .name on the caught exception
# A missing garbage .dylib (brokenlib/libBrokenNative.dylib via AL_MODULE_PATH)
# raises a catchable ImportError at import time (27.5.13).
# Line numbers below are asserted against this file's own layout.

import api_probe_mod as probe

# -- 0. garbage native library: catchable ImportError (27.5.13) ----------------
imp = ""
try {
  import BrokenNative
  imp = "imported?!"
} catch e : ImportError {
  imp = "import-error-caught"
} catch e {
  imp = "wrong-handler:" + type(e).name
}
assert(imp == "import-error-caught", %"garbage dylib must raise catchable ImportError, got {imp}")

# -- 1. ThrowError: plain RuntimeError with call-site location ----------------
r1 = ""
try {
  probe.throwPlain()
} catch e {
  r1 = %"type={type(e).name} msg={e.message} line={e.lineno}"
}
assert(r1 == "type=RuntimeError msg=probe-plain-error line=30",
       %"ThrowError must raise a located RuntimeError, got {r1}")

# -- 2. ThrowTypedError: MRO typed catch ---------------------------------------
r2 = ""
try {
  probe.throwTyped()
} catch e : ProbeError {
  r2 = %"matched cls={e.className} msg={e.message}"
} catch e {
  r2 = "wrong-handler:" + type(e).name
}
assert(r2 == "matched cls=ProbeError msg=probe-typed-msg",
       %"ThrowTypedError must support typed catch, got {r2}")

# -- 3. ThrowTypedErrorEx: extension attributes --------------------------------
r3 = ""
try {
  probe.throwEx()
} catch e : ProbeEx {
  r3 = %"code={e.code} ratio={e.ratio} tag={e.tag}"
} catch e {
  r3 = "wrong-handler:" + type(e).name
}
assert(r3 == "code=42 ratio=1.5 tag=tagval",
       %"ThrowTypedErrorEx extAttrs must round-trip, got {r3}")

# -- 4. (ImportError pinned in step 0 above)

<: "PASS: native error contract"
