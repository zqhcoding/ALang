#!al
# Test to demonstrate enhanced circular import error message
# This file will fail to compile due to circular import detection

import circular_a

<: "This should not run - circular import should be detected"