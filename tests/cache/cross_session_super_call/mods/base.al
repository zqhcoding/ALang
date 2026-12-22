# base.al -- mid chain class: class-qualified super-call.
import mods/grand.Grand as Grand

class Base(Grand) {
    function Chain() {
        return ["Base"] + Grand.Chain()
    }
}
