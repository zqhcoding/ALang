#!al
# Guard: an unclosed subscript at end of file is a hard positioned error,
# not a silent partial parse that compiles an empty module with exit 0
# (the unterminated-call twin was already fatal).
arr[1
