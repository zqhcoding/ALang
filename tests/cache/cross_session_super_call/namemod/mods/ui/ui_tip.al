# lib/ui/ui_tip.al
import ui/ui_widget.Bar as P13

class Tip(P13) {
    function Chain() {
        return ["Tip"] + P13.Chain()
    }
}
