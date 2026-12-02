#!al
# Guard: a try keyword without a body block is a compile error. The old
# parser logged and returned null, dropping the whole try and compiling the
# remaining lines as ordinary statements with no diagnostic.
try x
