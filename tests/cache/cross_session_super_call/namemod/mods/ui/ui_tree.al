# lib/ui/ui_tree.al
import ui/ui_widget.List as P5

class Tree(P5) {
    function Chain() {
        return ["Tree"] + P5.Chain()
    }
}
