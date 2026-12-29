#!al
# Child fixture: a terminal program. It switches its terminal to raw mode,
# draws one line and restores the cooked mode; the frame text proves both
# the raw-mode switch and the terminal output path.
setRawMode(true)
print("FRAME-OK")
setRawMode(false)
