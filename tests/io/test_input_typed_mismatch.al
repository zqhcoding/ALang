#!al
# Guard: a line that does not match the target's annotation raises ValueError
# naming the annotated type (an int-looking line into a float-annotated
# target is fine - it parses as float; the mismatch is a non-numeric line).
score : float = 0.0
>: score
<: "unreachable"
