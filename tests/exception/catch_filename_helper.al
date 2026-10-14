# Helper module for the throw-site filename test: every error raised here
# must report THIS file in the caught exception's message, never the entry
# script's file. Keep the line numbers of the throw sites stable; the test
# pins them.

class Probe {
    _caps = void
    function Top(fixed) {
        # Void-slot attribute read: the TypeError must carry this file.
        return _caps.height - fixed
    }
    function Divide(a, b) {
        # Zero divisor: the ArithmeticError must carry this file.
        return a / b
    }
}

function RaiseInHelper() {
    # User-thrown exception raised inside this module.
    throw Exception("raised in helper")
    return void
}

function SelfCatch() {
    # Thrown and caught inside the same module: the coroutine-slice catch
    # path (co self-throw) reports this file too.
    try {
        throw Exception("inner")
    } catch e {
        return str(e)
    }
}
