#!al
# Guiding error: parameter defaults must be literals (SPEC 6.2.1). Module
# level functions already reject `f(p = void)` at compile time; class
# methods must reject it the same way instead of accepting the declaration
# and failing calls at runtime with "missing required argument".
class Renderer {
    function Invalidate(rect = void) {
        return void
    }
}
