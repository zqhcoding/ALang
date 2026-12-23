# lib/ui/ui_bar.al
import ui/ui_widget.Pane as P12

class Bar(P12) {
    function Chain() {
        return ["Bar"] + P12.Chain()
    }
}
