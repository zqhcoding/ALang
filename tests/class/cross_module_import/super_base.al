# Helper module for the cross-module super-call repro: the parent class
# lives here, the caller imports it and calls Base.Touch() qualified.
class Base {
    v = 0
    function Touch() {
        this.v += 1
        return void
    }
    function Count() { return this.v }
}
