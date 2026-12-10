# Module hot reload: functions re-bind to fresh code, module-level state
# survives, structural class changes refuse with a guiding error, and a
# faulting body leaves the previous revision authoritative (atomicity).
import fs
import reload_lib as mathlib

# Establish a known base revision (the fixture may hold any revision from a
# previous run -- module state persists across reloads by design, so the
# sequence below re-anchors everything through reloads).
fs.writeFile("tests/module/hotreload/reload_lib.al",
             "version = 1\nfunction Compute(x) {\n    return x * 2\n}\n")
reload("reload_lib")
initial = mathlib.Compute(10)
assert(initial == 20, "known revision computes x*2, got " + str(initial))

# Function-body change: re-bound on reload.
fs.writeFile("tests/module/hotreload/reload_lib.al",
             "version = 1\nfunction Compute(x) {\n    return x * 5\n}\nclass Helper {\n    tag = 1\n}\n")
reload("reload_lib")
reloaded = mathlib.Compute(10)
assert(reloaded == 50, "the reloaded function computes x*5, got " + str(reloaded))

# Structural class change: Helper's attribute layout differs from the loaded
# revision -- rejected with a guiding restart error.
fs.writeFile("tests/module/hotreload/reload_lib.al",
             "version = 1\nfunction Compute(x) {\n    return x * 7\n}\nclass Helper {\n    tag = 2\n    extra = 3\n}\n")
rej = ""
try {
    reload("reload_lib")
} catch e {
    rej = str(e)
}
assert(rej.contains("changed structurally"), "structural change rejected, got: " + rej)
after = mathlib.Compute(10)
assert(after == 50, "the gated revision stays active, got " + str(after))

# Faulting body: the previous revision stays authoritative (atomicity).
fs.writeFile("tests/module/hotreload/reload_lib.al",
             "version = 1\nfunction Compute(x) {\n    return x * 9\n}\nthrow \"reload boom\"\n")
caught = ""
try {
    reload("reload_lib")
} catch e : str {
    caught = e
}
assert(caught.contains("reload boom"), "the body fault propagates catchably")
still = mathlib.Compute(10)
assert(still == 50, "the previous revision remains active after a fault, got " + str(still))

# restore the fixture for repeated runs
fs.writeFile("tests/module/hotreload/reload_lib.al",
             "version = 1\nfunction Compute(x) {\n    return x * 2\n}\n")
reload("reload_lib")
<: "module hot reload: PASS"
