# A declared method and a property accessor may not share a name: the
# dispatch chain (declared method > accessor > callable attribute) must stay
# unambiguous. (issue: class property accessors)
class Clashing {
    property tag {
        get { return tag }
        set(v) { tag = v }
    }

    function tag() {
        return 1
    }
}
