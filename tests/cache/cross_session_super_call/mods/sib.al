# sib.al -- session-1 subclass of Mid (sibling shape from the downstream tree).
import mods/mid.Mid as Mid

class Sib(Mid) {
    function Chain() {
        return ["Sib"] + Mid.Chain()
    }
}
