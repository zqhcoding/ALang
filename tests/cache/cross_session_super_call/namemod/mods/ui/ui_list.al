# lib/ui/ui_list.al
import ui/ui_widget.Panel as P4

class List(P4) {
    function Chain() {
        return ["List"] + P4.Chain()
    }
}
