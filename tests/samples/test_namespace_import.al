# Test namespace import
import module_a as ma

<: "PI = "
<: ma.PI
<: "\n"

result = ma.add(10, 20)
<: "ma.add(10, 20) = "
<: result
<: "\n"

ma.greet("World")