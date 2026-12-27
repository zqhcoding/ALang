#!al
# ALang REPL - shipped entry point.
# `al` with no script argument boots this module through the same eval-driven
# loop the interactive session uses; the module lives under the stdlib install
# directory (bin/../lib/repl) so any working directory reaches it.

import repl_core/core

function Main() {
    core.ReplLoop()
}
