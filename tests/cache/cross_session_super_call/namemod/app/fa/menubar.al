# app/fa/menubar.al -- downstream Menu (same name as the AUI Menu)
import ui/ui_menu.Menu as AuiMenu

class Menu(AuiMenu) {
    function Chain() {
        return ["FaMenu"] + AuiMenu.Chain()
    }
}
