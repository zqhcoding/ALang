# lib/ui/ui_menu.al
import ui/ui_widget.FindBar as P0

class Menu(P0) {
    function Chain() {
        return ["Menu"] + P0.Chain()
    }
}
