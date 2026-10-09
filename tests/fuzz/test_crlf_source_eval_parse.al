# Guard (lexer portability): a source text whose line endings are
# CRLF (Windows toolchains default) must parse identically to LF. The
# fixture embeds the CRLF bytes in a string and eval()s it, so it stays
# byte-exact regardless of checkout EOL conversion. Before the fix the
# trailing \r of each line reached the lexer and was rejected as an
# invisible "unrecognized character ''"; now it is stripped and the
# eval'd statements run with LF semantics.
crlf = "a = 2\r\nb = 3\r\nassert(a + b == 5)\r\nassert(true)"
eval(crlf)
print("crlf ok")
