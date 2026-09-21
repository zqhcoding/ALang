# Bug repro: same-name method shadows an imported class depending on
# module import order / path spelling.
#
# Shape (all stdlib, no external modules):
#   shadow_order/lib/modz.al      defines class ZOrder
#   shadow_order/pkg/mods.al      does `import ../lib/modz.ZOrder as ZOrder`
#                                  and defines class Screen with a SAME-NAME
#                                  method ZOrder; Init() calls bare `ZOrder()`
#   this test (flat)              imports the modz module first, then mods
#
# Spec 7.5.7 (priority #2, and its note) says: when a bare call name is a
# known class name, the compiler takes the NewObject path EVEN IF a
# same-name method exists (class name strictly outranks method). So
# Screen().Init() must store a ZOrder INSTANCE and sc.ZOrder() (the
# method) must return it.
#
# Observed: when the consumer imports the modz module BEFORE the mods
# module (as below), the bare `ZOrder()` inside Init resolves to the
# METHOD instead of the class, so this._zorder is assigned void and
# sc.ZOrder() returns void:
#   type(z).name == "void"
# Importing mods BEFORE modz (swapping the two import lines) resolves
# correctly. The same workload with both importers in the same directory
# does not trigger it; the module must be reached through different
# relative path spellings from different base directories.
#
# Expected: type(z).name == "ZOrder" regardless of import order.

import shadow_order/lib/modz
import shadow_order/pkg/mods.Screen as Screen

function Go() {
    sc = Screen().Init()
    z = sc.ZOrder()
    if type(z).name != "ZOrder" {
        throw Exception(%"expected ZOrder instance, got: {type(z).name}")
    }
}

Go()
<: "import-order class shadow repro passed\n"
