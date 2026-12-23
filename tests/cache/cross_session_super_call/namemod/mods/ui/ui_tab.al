# lib/ui/ui_tab.al
import ui/ui_widget.Tree as P6

class Tab(P6) {
    function Chain() {
        return ["Tab"] + P6.Chain()
    }
}
