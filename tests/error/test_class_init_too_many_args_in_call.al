#!al
# Same sequential-initializer arity error raised from inside a plain
# function: the caret must span the whole call expression. This stays an
# error after the same-class self-construction fix (3 args > 2 attrs), so it
# durably pins the error position.
class Point {
    x = 0
    y = 0
}
function Build() {
    return Point(1, 2, 3)
}
Build()
