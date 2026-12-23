# lib/ui/ui_status.al
import ui/ui_widget.Tab as P7

class Status(P7) {
    function Chain() {
        return ["Status"] + P7.Chain()
    }
}
