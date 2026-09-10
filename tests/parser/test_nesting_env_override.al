#!al
# Guard: AL_PARSE_DEPTH (pinned to 50 in
# .env) must take effect -- 100 nested parens exceed it and the error must
# carry the EFFECTIVE limit, proving the knob reached the parser.

x = ((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((
<: "unreachable"
