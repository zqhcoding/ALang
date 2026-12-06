#!al
# Regression guard: duplicate constant keys in a dict literal compiled
# silently and the runtime kept the last value. A literal repeated in one
# dict display is almost always a bug, so it is a compile error now (keys
# compare by parsed value; non-constant keys keep last-wins).
d = {"a": 1, "a": 2}
<: "unreachable"
