#!al
# Guard: a catch clause without its body block is a compile error, not a
# silently dropped clause with the tail parsed as stray statements.
try {
  x = 1
} catch e
