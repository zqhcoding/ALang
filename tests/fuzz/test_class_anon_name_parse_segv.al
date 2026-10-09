# RED guard (parser robustness): a `class` keyword with no name directly
# followed by `{` must fail with a positioned compile error, not crash.
# Current: ParseIdentifier returns null, MakeClassStmt dereferences it ->
# SIGSEGV. Desired: "expected class name" style error, exit 1, and the
# statements after the class are never reached.
class { }
print("survived - must not print")
