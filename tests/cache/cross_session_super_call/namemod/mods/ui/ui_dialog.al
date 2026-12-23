# lib/ui/ui_dialog.al
import ui/ui_widget.Header as P2

class Dialog(P2) {
    function Chain() {
        return ["Dialog"] + P2.Chain()
    }
}
