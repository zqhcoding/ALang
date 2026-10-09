# RED guard (parser/class semantics): a `class` statement inside a class
# body must be rejected or implemented - never silently dropped. Current
# behavior: `class B {}` inside `class A` parses to nothing: hasattr(A,
# "B") is false and the module exits 0 with no diagnostic, so later
# A.B references fail with a NameError far from the real cause.
# Desired (minimal fix): compile error "nested class definitions are
# not supported". Until fixed this test FAILs (no error, exit 0).
class A { class B {} }
assert(false, "nested class must be rejected or defined, not dropped (RED guard)")
