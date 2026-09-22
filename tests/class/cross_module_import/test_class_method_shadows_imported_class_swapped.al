# Swapped import order (mods before modz) must also resolve the class.
import shadow_order/pkg/mods.Screen as Screen
import shadow_order/lib/modz

function Go() {
    sc = Screen().Init()
    z = sc.ZOrder()
    if type(z).name != "ZOrder" {
        throw Exception(%"expected ZOrder instance, got: {type(z).name}")
    }
}

Go()
<: "swapped import order passed\n"
