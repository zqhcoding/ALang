# weak + accessor conflict in the other declaration order (weak first).
class WeakFirst {
    weak tag
    property tag {
        get { return tag }
    }
}
