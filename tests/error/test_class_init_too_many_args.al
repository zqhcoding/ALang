#!al
# Class sequential initializer: more positional args than attributes must
# fail compilation with the caret (^~~~) spanning the whole call expression,
# not a bare caret at column 0.
class Point {
    x = 0
    y = 0
}
p = Point(1, 2, 3, 4)
