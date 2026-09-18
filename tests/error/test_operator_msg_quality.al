#!al
# RED guard: operator error-message quality on the fused/const and
# string-store paths.
#
# 1. The fused BinaryAddConst/BinaryMulConst handlers must report the same
#    guiding message as the plain binary path ("only support int, float or
#    string binary operation[+], but got {...}") instead of the internal
#    "binary add const with unsupported type" wording.
# 2. Storing into a string by subscript must name the string target (and its
#    immutability), not "expected object slot for list subscript".
# 3. s.len() must carry the same guiding hint as the array form
#    ("'len' is a property, not a method -- use '.len' without parentheses").

# 1. fused const path (literal RHS triggers BinaryConstFusion)
msg = ""
try {
    x = true + true
} catch e {
    msg = %"{e}"
}
assert(msg.contains("only support"), "fused add error must match plain path text, got: " + msg)
assert(!msg.contains("const with unsupported type"), "internal fused wording must go, got: " + msg)

msg = ""
try {
    lst = [1, 2]
    y = lst * 2
} catch e {
    msg = %"{e}"
}
assert(msg.contains("only support"), "fused mul error must match plain path text, got: " + msg)

# 2. string element store message
msg = ""
try {
    s = "abc"
    s[0] = "x"
} catch e {
    msg = %"{e}"
}
assert(msg.contains("string"), "string store error must name the string target, got: " + msg)

# 3. s.len() guiding hint
msg = ""
try {
    t = "abc"
    n = t.len()
} catch e {
    msg = %"{e}"
}
assert(msg.contains("property"), "s.len() must hint the property form, got: " + msg)

<: "operator-msg-quality OK"
