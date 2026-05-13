# Module B - imports and uses Module A

import module_a

# Use imported function
result = add(10, 20)
<: "add(10, 20) = "
<: result
<: "\n"

# Use imported function with calculations
value = multiply(7, 8)
<: "multiply(7, 8) = "
<: value
<: "\n"

# Use imported function greet
greet("World")
<: "\n"

# Mix local and imported symbols
local_val = 100
combined = add(local_val, multiply(5, 6))
<: "add(100, multiply(5, 6)) = "
<: combined
<: "\n"