#!al
# Entry program for the self-extract (SFX) end-to-end fixture.
#
# Imports a module that lives inside the bundle manifest (helper), the
# pre-compiled stdlib logging module (resolved dynamically from the
# extraction root), and native modules pulled in transitively by logging
# (fs/http/socket/time/sys DLLs). Echoes the received script arguments so
# the packed-argument contract is observable end to end.

import helper
import logging
import sys

<: "sfx-e2e:main"
<: "add=" + str(helper.Add(2, 3))
<: "tag=" + helper.Tag()
<: "lvl=" + str(logging.INFO)

assert(sys.argv.len >= 1)
<: "argc=" + str(sys.argv.len)
if sys.argv.len > 1 {
    <: "argv1=" + sys.argv[1]
}
if sys.argv.len > 2 {
    <: "argv2=" + sys.argv[2]
}
<: "opts=" + str(sys.opts)
<: "sfx-e2e:done"
