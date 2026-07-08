#!al
# Consumer X: imports triple_shared by simple name
# (same as main's "modules/triple_shared" after path resolution)

import triple_shared

function ReadVal() { return triple_shared.GetVal() }
function DoInc() { triple_shared.Inc() }
