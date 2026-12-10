# Duplicate property declaration in the same class body is a compile error;
# an inherited attribute may be re-declared as an accessor (override).
class Dup {
    property tag {
        get { return tag }
    }
    property tag {
        set(v) { tag = v }
    }
}
