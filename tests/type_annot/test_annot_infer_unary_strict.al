#!al
# Regression guard: annotation inference used to return Unknown for unary
# expressions, so `x : float = -5` skipped the annotation check entirely
# while the literal form `x : float = 5` was rejected. SPEC annotations are
# strict in both directions; unary minus keeps the operand's numeric kind,
# so the negative-int form now fails like the literal form.
x : float = -5
<: "unreachable"
