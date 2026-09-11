#!al
# Regression guard: a plain class inheriting a NATIVE class (e.g. Exception)
# must fail compilation with a guiding error, never a compiler SEGV.
#
# Pre-fix behavior: exit 139 (SIGSEGV) with no diagnostic. The native base
# ClassInfo carries attrNames without attrDefaults (no compiler Code entry,
# classCodeIndex sentinel), and the inheritance copy loop in CompileClass
# indexed the empty attrDefaults vector in lockstep with attrNames.
#
# Spec sec.7.11: plain classes cannot inherit native classes yet -- the
# failure mode is a compile-time rejection with a guiding message.

class MyErr(Exception) {}
<: "unreachable"
