# Test: native module import via string literal
import "test_native_mod"

result = test_native_mod.add(1, 2)
<: result
greeting = test_native_mod.greet("world")
<: greeting
lst = test_native_mod.make_list()
<: lst.len