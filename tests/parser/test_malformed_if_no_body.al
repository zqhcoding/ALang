#!al
# Guard: `if` without a `{` block body — clean parse error, no crash.
if true
<: "unreachable"
