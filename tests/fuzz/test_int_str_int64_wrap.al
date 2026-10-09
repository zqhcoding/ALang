# Guard (builtin int conversion): int() on a digit string outside
# [-2^63, 2^63-1] must uniformly raise ValueError. Before the fix
# INT64_MAX+1 ("9223372036854775808") silently wrapped to INT64_MIN
# (-9223372036854775808, rc=0) while longer strings raised - the same
# function had two overflow behaviors depending on digit count. The
# in-range boundaries stay parseable, every out-of-range form raises.
print(int("9223372036854775807"))
print(int("-9223372036854775808"))
try {
    v = int("9223372036854775808")
    assert(false, %"int('...808') must raise ValueError, got {v}")
} catch e {
    assert(str(e).find("cannot convert") >= 0, %"unexpected error: {e}")
}
try {
    v = int("-9223372036854775809")
    assert(false, %"int('...809') must raise ValueError, got {v}")
} catch e {
    assert(str(e).find("cannot convert") >= 0, %"unexpected error: {e}")
}
try {
    v = int("18446744073709551616")
    assert(false, %"int('2^64') must raise ValueError, got {v}")
} catch e {
    assert(str(e).find("cannot convert") >= 0, %"unexpected error: {e}")
}
try {
    v = int("0xFFFFFFFFFFFFFFFF")
    assert(false, %"int('0xFF..FF') must raise ValueError, got {v}")
} catch e {
    assert(str(e).find("cannot convert") >= 0, %"unexpected error: {e}")
}
print("int overflow guard ok")
