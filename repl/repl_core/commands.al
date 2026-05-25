#!al
# REPL command definitions and handlers

import repl_core/config as cfg
import repl_utils/array_utils as arr_utils

function is_repl_command(input) {
    commands = [":help", ":quit", ":history", ":clear", ":version", ":about",
                ":specials", ":status", ":h", ":q", ":hi", ":c", ":v", ":a", ":s", ":st"]
    return arr_utils.array_contains(commands, input)
}

function handle_help() {
    for line : cfg.REPL_HELP_TEXT {
        <: line + "\n"
    }
}

function handle_about() {
    for line : cfg.REPL_ABOUT_TEXT {
        <: line + "\n"
    }
}

function handle_version() {
    <: f"A-Lang REPL v{cfg.REPL_VERSION}\n"
}

function handle_command(cmd) {
    # Returns command type: "quit", "clear", "history", "specials", "status", "continue"

    if cmd == ":help" {
        handle_help()
        return "continue"
    }
    if cmd == ":h" {
        handle_help()
        return "continue"
    }
    if cmd == ":quit" {
        return "quit"
    }
    if cmd == ":q" {
        return "quit"
    }
    if cmd == ":about" {
        handle_about()
        return "continue"
    }
    if cmd == ":a" {
        handle_about()
        return "continue"
    }
    if cmd == ":version" {
        handle_version()
        return "continue"
    }
    if cmd == ":v" {
        handle_version()
        return "continue"
    }
    if cmd == ":clear" {
        return "clear"
    }
    if cmd == ":c" {
        return "clear"
    }
    if cmd == ":history" {
        return "history"
    }
    if cmd == ":hi" {
        return "history"
    }
    if cmd == ":specials" {
        return "specials"
    }
    if cmd == ":s" {
        return "specials"
    }
    if cmd == ":status" {
        return "status"
    }
    if cmd == ":st" {
        return "status"
    }
    <: f"Unknown command: {cmd}\n"
    <: "Type :help for available commands.\n"
    return "continue"
}