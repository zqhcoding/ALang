#!al
# Entry program for the self-extract (SFX) end-to-end fixture.
#
# Imports a module that lives inside the bundle manifest (helper), the
# pre-compiled stdlib logging module (resolved dynamically from the
# extraction root, exercising the N2 scenario), and native modules pulled
# in transitively by logging (fs/http/socket/time/sys DLLs).

import helper
import logging
import sys

<: "sfx-e2e:main"
<: "add=" + str(helper.Add(2, 3))
<: "tag=" + helper.Tag()
<: "lvl=" + str(logging.INFO)

assert(sys.argv.len == 3)
<: "arg1=" + sys.argv[1]
<: "arg2=" + sys.argv[2]
<: "sfx-e2e:done"
