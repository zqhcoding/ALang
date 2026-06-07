# Test: native module import (identifier syntax)
import testNativeMod

<: testNativeMod.add(1, 2)
<: testNativeMod.greet("world")
<: testNativeMod.MakeList().len