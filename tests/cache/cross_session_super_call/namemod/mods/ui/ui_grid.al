# lib/ui/ui_grid.al
import ui/ui_widget.Form as P9

class Grid(P9) {
    function Chain() {
        return ["Grid"] + P9.Chain()
    }
}
