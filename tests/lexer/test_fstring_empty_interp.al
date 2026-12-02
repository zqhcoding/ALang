#!al
# Guard: an empty {} interpolation is a compile error. The old expansion
# dropped it silently, so %-"a{}b"- produced "ab" - the program text was
# edited without a diagnostic.
x = %"a{}b"
