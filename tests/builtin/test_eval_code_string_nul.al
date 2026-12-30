#!al
# Guard: eval and exec must not run only the prefix of a code string that
# holds a NUL byte. Both read the code through a NUL-terminated view, so the
# text after the first NUL was dropped without any error. Either the whole
# string is code, or the call reports the NUL; a silent prefix run is wrong.

nul = b"\x00".decode("utf-8")
code = "x = 1" + nul + "\nx = 2"
x = 0
raised = false
try {
    eval(code)
} catch e {
    raised = true
}
assert(raised || x == 2, %"eval dropped the code after a NUL byte: x={x}")

script = "y = 1" + nul + "\ny = 2"
y = 0
raised = false
try {
    exec(script)
} catch e {
    raised = true
}
assert(raised || y == 2, %"exec dropped the code after a NUL byte: y={y}")
println("PASS eval and exec honor the whole code string")
