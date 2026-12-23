# lib/ui/ui_header.al
import ui/ui_widget.Menu as P1

class Header(P1) {
    function Chain() {
        return ["Header"] + P1.Chain()
    }
}
