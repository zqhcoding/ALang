#!al
# Display formatting for the REPL. Results render through repr() so strings
# show quoted (Python/Node behavior) and containers show their literal form;
# void stays silent. The output operator writes straight to stdout, so the
# raw-mode editor can interleave redraws with evaluation output.

import ../repl_core/config as cfg

function DisplayWelcome() {
    <: "\n"
    <: "========================================\n"
    <: %"  {cfg.REPL_WELCOME_MSG}\n"
    <: %"  {cfg.REPL_WELCOME_DETAIL}\n"
    <: "========================================\n"
    <: "\n"
}

function DisplayExit() {
    <: "\n"
    <: %"{cfg.REPL_EXIT_MSG}\n"
}

function DisplayResult(value) {
    if value == void {
        return
    }
    <: "=> " + repr(value) + "\n"
}

function DisplayError(msg) {
    <: %"!! Error: {msg}\n"
}
