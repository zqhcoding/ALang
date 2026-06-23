# Helper module: imports counter via a relative parent path.
# The main test uses "modules/dedup/counter" (from tests/module/).
# This module uses "../dedup/counter" to reach the same physical file
# from a different path string — triggering the dedup bug.

import ../dedup/counter

function IncViaCaller() {
    counter.IncCount()
}

function GetViaCaller() {
    return counter.GetCount()
}

function SetViaCaller(v) {
    counter.SetCount(v)
}
