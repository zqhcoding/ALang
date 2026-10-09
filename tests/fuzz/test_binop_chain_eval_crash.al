# RED guard (compile robustness): a long left-associative binary-op chain
# built at runtime and fed to eval() must never crash the process. The
# compiler's expression walker recurses per chain item with no depth
# bound; the parse-depth limit guards the parser loop, not the compiler
# recursion, so ~20k chain items exhaust the 8MB C++ stack -> SIGSEGV.
# Desired: a compile error (deep nesting / resource limit), exit 1.
# Until then this guard is expected to FAIL via the .expected verdict.
function BuildChain() {
    s = "x = 1"
    for i : range(20000) { s = s + "+1" }
    return s
}
print("eval start")
eval(BuildChain())
print("eval survived")
