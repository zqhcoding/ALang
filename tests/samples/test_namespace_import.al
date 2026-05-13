# Test namespace import
import module_a as ma

<: f"PI = {ma.PI}\n"

result = ma.add(10, 20)
<: f"ma.add(10, 20) = {result}\n"

ma.greet("World")