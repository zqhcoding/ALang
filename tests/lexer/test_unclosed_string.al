#!al
# Guard: unterminated string literal spanning to EOF -> clean error, no crash.
# (Pattern deliberately avoids the misspelled "unexcepted" prefix — the typo
# is filed separately; the guard pins the stable message suffix.)
x = "never closed
<: "unreachable"
