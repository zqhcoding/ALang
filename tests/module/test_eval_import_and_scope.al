#!al
# Guard: eval/exec module behavior.
#   1. `eval("import mod")` resolves at the run's root entry dir (the same
#      anchor as the main compile) - "<eval>" has no parent directory, so
#      the loader fell back to cwd-only search and every eval import failed
#      with ImportError even for modules next to the entry script.
#   2. An eval running inside an imported module writes the namespace its
#      reads resolve against. The old sync wrote the entry module's globals
#      unconditionally: the module function saw its own old value and the
#      entry module's slot changed (read/write split).

# --- eval import (module beside the entry script) ---
r = eval("import eval_fixture_mod\nprint(\"in-eval-z=\" + str(eval_fixture_mod.evfix_z))")
assert(r == void || type(r).name == "object", "eval import must run to completion")

# The import binding syncs into the entry globals: a later eval sees it.
r2 = eval("print(\"again-z=\" + str(eval_fixture_mod.evfix_z))")

# --- read/write symmetry inside an imported module ---
probe = eval_fixture_mod.evfix_setw()
assert(probe == 9, %"the eval write must be visible to the module function itself, saw {str(probe)}")
assert(eval_fixture_mod.evfix_q == 9, %"the eval write must land in the module namespace, saw {str(eval_fixture_mod.evfix_q)}")

# --- top-level eval writes still target the entry module's globals ---
top = eval("top_x = 7")
assert(top_x == 7, %"top-level eval writes still reach entry globals, saw {str(top_x)}")

print("eval import and scope guard complete")
