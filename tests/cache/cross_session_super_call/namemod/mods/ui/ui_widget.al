# lib/ui/ui_widget.al -- base of the AUI-like chain
class Widget {
    function Chain() {
        return ["Widget"]
    }
}

class ScrollableMixin {
    function Mix() {
        return ["Mixin"]
    }
}

class FindBar(ScrollableMixin, Widget) {
    function Chain() {
        return ["AuiFindBar"] + Widget.Chain()
    }
}
