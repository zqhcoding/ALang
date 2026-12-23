# lib/ui/ui_panel.al
import ui/ui_widget.Dialog as P3

class Panel(P3) {
    function Chain() {
        return ["Panel"] + P3.Chain()
    }
}
