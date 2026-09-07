#!al
# Division by zero inside a hot traced loop must raise the interpreter's
# ZeroDivisionError. Before the fix the JIT-compiled path had no zero guard:
# arm64 sdiv silently returned 0 and the loop kept running with garbage
# quotients, and x86 idiv would raise SIGFPE instead of the language error.
i = 0
n = 2990
q = 0
while i < 3000 {
    q = i / n
    n = n - 1
    i += 1
}
