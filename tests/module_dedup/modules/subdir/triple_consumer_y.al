#!al
# Consumer Y: imports triple_shared via "../" relative path
# This is the third different path to the same file

import ../triple_shared

function FetchVal() { return triple_shared.GetVal() }
function DoInc() { triple_shared.Inc() }
