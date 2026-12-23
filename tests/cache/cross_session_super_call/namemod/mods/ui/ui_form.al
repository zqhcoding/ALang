# lib/ui/ui_form.al
import ui/ui_widget.Status as P8

class Form(P8) {
    function Chain() {
        return ["Form"] + P8.Chain()
    }
}
