#!al
# Regression guard: dict[K, V] parameters are declared but
# never validated. dict params participate in validation
# like list/set — SPEC §18.4 declares it (target state), implementation
# follows. Currently ExprType_Dict infers kind only (no key/value params,
# compiler.cc:530-532) so an int-keyed/str-valued dict passes dict[str, int].
#
# Desired: compile error ("type mismatch for variable").
d : dict[str, int] = {1: "a"}
<: "unreachable"
