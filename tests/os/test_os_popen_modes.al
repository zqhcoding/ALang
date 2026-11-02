#!al
# Guard: popen/popenBytes accept only "r"/"w" (SPEC 12.3.9).
#
# The "rb"/"wb" modes were whitelisted but POSIX popen(3) itself rejects a
# "b" modifier, so the calls failed late with a misleading spawn error.
# They now fail at the mode check with a guiding ValueError; pipes are byte
# channels and popenBytes is the binary interface.
import os

for fnName : ["popen", "popenBytes"] {
    for badMode : ["rb", "wb", "rt", "x"] {
        failed = false
        try {
            if fnName == "popen" {
                os.popen("true", badMode)
            } else {
                os.popenBytes("true", badMode)
            }
        } catch e {
            failed = e.message.contains("mode must be")
        }
        assert(failed, fnName + "(\"" + badMode + "\") must raise the guiding mode error")
    }
}

out = os.popen("echo hi", "r")
assert(out.contains("hi"), "\"r\" mode still works, got " + out)
b = os.popenBytes("echo hi", "r")
assert(b.len > 0, "\"r\" mode on popenBytes still works")
wOut = os.popen("cat > /dev/null", "w")
assert(type(wOut).name == "str", "\"w\" mode is accepted (one-shot drain contract)")

<: "test_os_popen_modes: PASS"
