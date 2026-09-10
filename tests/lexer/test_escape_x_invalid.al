#!al
# Guard: \x escape with a non-hex second digit -> invalid \x escape error
# (lang/c/lexer/lexer.cc:684-692). Note "\x4" (only ONE trailing char) hits
# the incomplete branch instead — see test_escape_x_incomplete.expected.
x = "\x4g"
<: "unreachable"
