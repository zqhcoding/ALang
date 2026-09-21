# Module that defines the target classes.
class ZLayer {
    z = 0
}

class ZOrder {
    layers = []
    topZ = 0
    function Add(w) {
        this.layers.append(w)
        return void
    }
}
