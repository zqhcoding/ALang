#!al
# Bare-name declaration (4.8) compile error: a compound assignment reads the
# right-hand side first, so it cannot be the first assignment of a
# maybe-unassigned name. The documented work-around is `h = void` first.
h
h += 1
print(h)
