# Test import single symbol
import module_a.PI as myPI
import module_a.add as myAdd

<: "myPI = "
<: myPI
<: "\n"

result = myAdd(10, 20)
<: "myAdd(10, 20) = "
<: result
<: "\n"