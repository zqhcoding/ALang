# Test import without alias - use module name as namespace
import module_a

<: f"PI = {module_a.PI}\n"

result = module_a.add(10, 20)
<: f"module_a.add(10, 20) = {result}\n"