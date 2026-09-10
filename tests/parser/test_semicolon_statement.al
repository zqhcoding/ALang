#!al
# Guard (SPEC §16.8): `;` at statement end is a compile error with a guiding
# message; semicolons are only valid inside module initializer parens (§12.2).
x = 5;
<: "unreachable"
