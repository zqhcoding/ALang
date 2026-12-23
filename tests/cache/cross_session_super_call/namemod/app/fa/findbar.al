# app/fa/findbar.al -- downstream FindBar (same name as the AUI FindBar)
import ui/ui_widget.FindBar as AuiFindBar

class FindBar(AuiFindBar) {
    function Chain() {
        return ["FaFindBar"] + AuiFindBar.Chain()
    }
}
