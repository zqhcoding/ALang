# A class defined inside a function body: its methods reference the enclosing
# function's local variable. Per SPEC 6.7.1 the read resolves automatically
# through an upvalue, and the write with `extern` must reach the outer
# variable. The closure created for the method during class instantiation
# carries the captured upvalue array; the method-call dispatch must bind that
# array on the callee frame (the plain-function call path does).
#
# Observed (broken): the methodTable fast path in InstCallMethod/Imm/Kw/
# Explicit pushes the method frame without ever setting frame->upvalues, so
# the first LoadUpvalue/StoreUpvalue in the method body dereferences the null
# upvalue array (SIGSEGV, fault addr 0x0). Compare: fetching the method as an
# attribute first and calling the resulting function works (that fallback
# path binds upvalues), only the method-call syntax crashes.

func makeBox() {
    x = 41

    class Box {
        func get() {
            return x
        }
        func set(v) {
            extern x
            x = v
            return x
        }
    }

    b = Box()
    assert(b.get() == 41)
    assert(b.set(43) == 43)
    assert(x == 43)
    return Box
}

K = makeBox()
assert(K != void)
print("PASS")
