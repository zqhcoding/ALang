#!al
# Module initializer test - only () syntax supported
import module_test_a(PI=2.718)
<: module_test_a.PI
<: module_test_a.VERSION
<: module_test_a.add(3, 7)
