#!al
# Guard: importing a broken native library raises a catchable ImportError
# (SPEC 27.5.13). libBrokenNative.dylib sits next to this test and is a text
# file, so dlopen must fail at runtime import and the error must be catchable
# instead of aborting the process.

imp = ""
try {
  import BrokenNative
  imp = "imported?!"
} catch e : ImportError {
  imp = "import-error-caught:" + type(e).name
} catch e {
  imp = "wrong-handler:" + type(e).name
}
assert(imp == "import-error-caught:ImportError",
       %"garbage dylib must raise catchable ImportError, got {imp}")

<: "PASS: broken native library ImportError"
