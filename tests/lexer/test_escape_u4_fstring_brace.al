#!al
# Guard: "\u" directly followed by an f-string interpolation brace leaves a
# dangling "\u" text segment (the escape needs exactly 4 hex digits; braces
# are NOT hex) -> compile error. Use chr() or interpolation instead.
x = %"\u{41}"
<: "unreachable"
