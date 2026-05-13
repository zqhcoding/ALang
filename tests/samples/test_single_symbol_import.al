# Test import single symbol
import module_a.PI as myPI
import module_a.add as myAdd

<: f"myPI = {myPI}\n"

result = myAdd(10, 20)
<: f"myAdd(10, 20) = {result}\n"