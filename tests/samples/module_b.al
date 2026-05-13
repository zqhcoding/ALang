# Module B - imports and uses Module A with namespace

import module_a as ma

# Use imported variable through namespace
<: f"PI = {ma.PI}\n"

# Use imported function through namespace
result = ma.add(10, 20)
<: f"ma.add(10, 20) = {result}\n"

# Use imported function with calculations
value = ma.multiply(ma.PI, 2)
<: f"ma.multiply(ma.PI, 2) = {value}\n"

# Use imported function greet
ma.greet("World")
<: "\n"

# Mix local and imported symbols
local_val = 100
combined = ma.add(local_val, ma.multiply(5, 6))
<: f"ma.add(100, ma.multiply(5, 6)) = {combined}\n"