# lib/ui/ui_pane.al
import ui/ui_widget.Nav as P11

class Pane(P11) {
    function Chain() {
        return ["Pane"] + P11.Chain()
    }
}
