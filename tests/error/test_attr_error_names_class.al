#!al
# A failed attribute read names the receiver's class. The plain "object
# has no attribute" shape carried no type context, so a fault surfaced
# through generic dispatch (an event delivered to the wrong handler
# family, a dict-shaped payload) could not be attributed to the
# receiver's type from the error alone.
class Rect {
    width = 0
}

Rect().height
