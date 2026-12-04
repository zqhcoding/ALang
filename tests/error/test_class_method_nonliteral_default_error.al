#!al
# Guiding error: parameter defaults must be compile-time constants. A class
# method must reject a variable reference instead of accepting the declaration
# and failing calls at runtime with "missing required argument".
class Renderer {
    function Invalidate(rect = missingValue) {
        return void
    }
}
