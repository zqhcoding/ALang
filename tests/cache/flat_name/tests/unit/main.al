# Nested entry script, at a DIFFERENT directory level than the shared module.
# "import ../../agent/core" points outside the entry script's directory, so
# the compiler's canonical module name derivation falls back to the module
# basename only ("core"), DROPPING the "agent/" path segment. The same module
# therefore receives a different canonical identity here than from root_main.al.
#
# First run works (all modules compiled & preloaded together). A second run
# hits the main .alc cache; the module identity "core" is lost at runtime,
# so module resolution fails with "module 'core' not found".
import ../../agent/core

<: "nested:" + str(core.x) + ":" + str(core.get())
<: "\n"