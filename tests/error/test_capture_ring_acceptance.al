#!al
# Guard: the nested capture-cycle rejection fires only on rings that cannot
# be freed.
# 1. A closure defined inside a nested function reads that function's own
#    name (here a function inside F returns F). The read binds the closure
#    of F that is running, so the closure of F carries no binding of itself
#    and the program compiles and runs. This shape used to be rejected as a
#    ring (F -> F) because the value was relayed through the closure of F.
# 2. Two sibling functions inside one middle scope where the second one is
#    defined after the first one captured its name: the read in the first
#    sibling binds the second sibling (a function body binds its nested
#    function names as a whole), so each function holds the other and the
#    compiler rejects the ring. Renaming the second function removes the
#    ring and the program runs.
import fs
import os
import path
import sys

function Make() {
    function F() {
        function Inner() {
            return F
        }
        return Inner
    }
    return F
}
f = Make()
g = f()
assert(str(type(g)) == "function", "own-name nested read must compile and return a function: " + str(type(g)))
assert(g() == f, "the nested read must return the running closure of F")

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_capture_ring_" + str(os.pid()))
exe = path.join(path.dirName(path.dirName(path.dirName(sys.argv[0]))), "output", "bin",
    sys.platform == "windows" ? "al.exe" : "al")
ring = 'function Outer() {\n'
ring += '    function N() { return 1 }\n'
ring += '    function Q() {\n'
ring += '        function Helper() {\n'
ring += '            return N\n'
ring += '        }\n'
ring += '        function N() {\n'
ring += '            return Helper\n'
ring += '        }\n'
ring += '        return [Helper, N]\n'
ring += '    }\n'
ring += '    return Q\n'
ring += '}\n'
ring += 'p = Outer()()\n'
ring += 'println("ring-compiled")\n'
renamed = ring.replace("function N() {\n            return Helper", "function N2() {\n            return Helper")
renamed = renamed.replace("return [Helper, N]", "return [Helper, N2]")
renamed = renamed.replace("ring-compiled", "control-ok")
assert(renamed.contains("N2") && !renamed.contains("ring-compiled"), "the renamed control must differ from the ring program")
fs.mkDir(scratch)
try {
    fs.writeFile(scratch + "/ring.al", ring)
    out = os.popen(%"{exe} {scratch}/ring.al 2>&1", "r")
    assert(!out.contains("ring-compiled"), "the sibling ring must not run: " + out)
    assert(out.contains("nested function closures capture each other"), "the sibling ring must be rejected as a capture ring: " + out)
    fs.writeFile(scratch + "/control.al", renamed)
    out2 = os.popen(%"{exe} {scratch}/control.al 2>&1", "r")
    assert(out2.contains("control-ok"), "the renamed control must compile and run: " + out2)
} finally {
    fs.removeTree(scratch)
}
println("PASS capture ring acceptance")
