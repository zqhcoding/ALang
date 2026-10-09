# RED guard (lexer portability): a source text whose line endings are
# CRLF (Windows toolchains default) must parse identically to LF. The
# scratch form embeds the CRLF bytes in a string and eval()s it, so the
# fixture stays byte-exact regardless of checkout EOL conversion.
# Current behavior: the \r byte reaches the lexer and is reported as
# `unrecognized character ''` -> eval raises, exit 1 before the assert.
# Desired: eval succeeds, "a" and "b" execute, the CRLF is stripped.
# Until fixed this guard FAILs (no assertion can even run).
crlf = "print(\"a\")\r\nprint(\"b\")"
eval(crlf)
assert(false, "CRLF source must parse like LF (RED guard)")
