# Dependency-change fingerprint fixture: the child module's class bakes this
# base's literal attribute default into its own bytecode cache.
class DepFixBase {
    level = 1
    function lv() {
        return this.level
    }
}
