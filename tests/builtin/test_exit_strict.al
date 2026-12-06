#!al
# exit(code) takes an int (SPEC): the old path silently truncated a float
# (1.9 -> 1) and turned bool/string into exit code 0, which read as a clean
# exit. Non-int codes are TypeErrors now.
exit(true)
<: "unreachable"
