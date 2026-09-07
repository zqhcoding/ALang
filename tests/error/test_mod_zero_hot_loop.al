#!al
# Modulo by zero inside a hot traced loop must raise the interpreter's
# ZeroDivisionError. Before the fix the JIT-compiled IR_MOD_INT had no zero
# guard: arm64 sdiv-based modulo silently produced garbage, and x86 idiv
# would raise SIGFPE instead of the language error.
i = 0
n = 2990
r = 0
while i < 3000 {
    r = i % n
    n = n - 1
    i += 1
}
