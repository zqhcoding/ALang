# Test import functions with namespace
import module_a as ma

# Use imported functions through namespace
result = ma.add(10, 20)
<: "ma.add(10, 20) = "
<: result
<: "\n"

result2 = ma.multiply(5, 6)
<: "ma.multiply(5, 6) = "
<: result2
<: "\n"

ma.greet("World")
<: "\n"