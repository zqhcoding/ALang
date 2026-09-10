#!al
# Guard: no numeric widening in annotations — a float literal
# cannot initialize an int annotation either (use int(x) explicitly).
x : int = 5.5
<: "unreachable"
