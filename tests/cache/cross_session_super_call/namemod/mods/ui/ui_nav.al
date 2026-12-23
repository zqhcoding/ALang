# lib/ui/ui_nav.al
import ui/ui_widget.Grid as P10

class Nav(P10) {
    function Chain() {
        return ["Nav"] + P10.Chain()
    }
}
