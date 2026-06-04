# Test: native module import (identifier syntax)
import test_native_mod

<: test_native_mod.add(1, 2)
<: test_native_mod.greet("world")
<: test_native_mod.make_list().len