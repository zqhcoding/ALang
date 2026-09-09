#!al
# Regression: a runtime error thrown inside an f-string interpolation must
# report the f-string's actual source line (and a column inside the
# interpolation region), not line 1. Previously the interpolation expressions
# were lexed from a stripped sub-source, so their tokens all carried line 1.

function DivZero() {
    return 0
}

got = ""
try {
    s = %"bad = {1 / DivZero()}"
} catch e {
    got = str(e)
}

parts = got.split(":")
errLine = int(parts[len(parts)-4])
errCol = int(parts[len(parts)-3])
assert(errLine == 13)
assert(errCol > 5)
print("test_fstring_interp_error_line: PASS line=" + str(errLine) + " col=" + str(errCol))