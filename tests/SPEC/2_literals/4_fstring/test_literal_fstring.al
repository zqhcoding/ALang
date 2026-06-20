#!al

# §2.4: formatted string literals %"..." / f"..."

# Basic variable interpolation with %"
x = 42
result = %"value={x}"
assert(result == "value=42")
<: "PASS: %\"...{x}...\"\n"

# f"..." compatibility syntax
result2 = f"x={x}"
assert(result2 == "x=42")
<: "PASS: f\"...{x}...\"\n"

# Multiple variables
a = 1
b = 2
c = 3
result3 = %"a={a}, b={b}, c={c}"
assert(result3 == "a=1, b=2, c=3")
<: "PASS: multi-variable interpolation\n"

# Expression interpolation
y = 5
z = 10
result4 = %"x + y = {y + z}"
assert(result4 == "x + y = 15")
<: "PASS: expression interpolation\n"

# Escaped braces
result5 = %"literal {{ brace }}"
assert(result5 == "literal { brace }")
<: "PASS: escaped braces {{ }}\n"

result6 = %"{{x = {42}}}"
assert(result6 == "{x = 42}")
<: "PASS: mixed escape and interpolation\n"
