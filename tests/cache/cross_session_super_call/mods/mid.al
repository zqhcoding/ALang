# mid.al -- subclass with a class-qualified super-call.
import mods/base.Base as Base

class Mid(Base) {
    function Chain() {
        return ["Mid"] + Base.Chain()
    }
}
