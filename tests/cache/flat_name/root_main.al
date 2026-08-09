# Root-level entry script.
# "import agent/core" resolves to [ROOT]/agent/core.al which IS under the
# entry script's directory (the project root), so the canonical module name
# keeps the full "agent/core" prefix. Its cache (and bytecode identity) is
# therefore stable, and a second cache-hit run also resolves at runtime.
import agent/core

<: "root:" + str(core.x) + ":" + str(core.get())
<: "\n"