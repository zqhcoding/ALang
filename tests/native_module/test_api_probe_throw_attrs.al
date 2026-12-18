#!al
# Positive pins for the native-module error contract:
#   - raisePlain reports a plain RuntimeError carrying the ALang call-site
#     location (filename/lineno/colStart/colLen)
#   - RaiseError raises a catchable exception whose className supports
#     MRO-based typed catch matching
#   - RaiseError carries INT/FLOAT/STRING extension attributes readable
#     as .name on the caught exception
# A missing garbage .dylib (brokenlib/libBrokenNative.dylib via AL_MODULE_PATH)
# raises a catchable ImportError at import time.
# Line numbers below are asserted against this file's own layout.

import api_probe_mod as probe

# -- 0. garbage native library: catchable ImportError ----------------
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

# -- 1. raisePlain: plain RuntimeError with call-site location -----------------
r1 = ""
try {
  probe.raisePlain()
} catch e {
  r1 = %"type={type(e).name} msg={e.message} line={e.lineno}"
}
assert(r1 == "type=RuntimeError msg=probe-plain-error line=30",
       %"raisePlain must surface a located RuntimeError, got {r1}")

# -- 2. typed RaiseError: MRO catch --------------------------------------------
r2 = ""
try {
  probe.raiseTyped()
} catch e : ProbeError {
  r2 = %"matched cls={e.className} msg={e.message}"
} catch e {
  r2 = "wrong-handler:" + type(e).name
}
assert(r2 == "matched cls=ProbeError msg=probe-typed-msg",
       %"typed RaiseError must support catch, got {r2}")

# -- 3. RaiseError extension attributes ----------------------------------------
r3 = ""
try {
  probe.raiseEx()
} catch e : ProbeEx {
  r3 = %"code={e.code} ratio={e.ratio} tag={e.tag}"
} catch e {
  r3 = "wrong-handler:" + type(e).name
}
assert(r3 == "code=42 ratio=1.5 tag=tagval",
       %"RaiseError extAttrs must round-trip, got {r3}")

# -- 4. (ImportError pinned in step 0 above)

<: "PASS: native error contract"
