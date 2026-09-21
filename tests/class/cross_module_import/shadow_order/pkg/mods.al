# Module that imports the class under the same name as one of its own
# methods, and instantiates it inside Init (spec 7.5.7 priority #2: a
# known class name must take the NewObject path even when a same-name
# method exists).
import ../lib/modz.ZOrder as ZOrder

class Screen {
    _zorder = void

    function Init() {
        this._zorder = ZOrder()
        return this
    }

    function ZOrder() {
        return this._zorder
    }
}
