#!al
# REPL command definitions and handlers

import config as cfg
import ../repl_utils/array_utils as arr_utils

function IsReplCommand(input) {
    commands = ["/", "/help", "/quit", "/history", "/clear", "/version", "/about",
                "/specials", "/status", "/h", "/q", "/hi", "/c", "/v", "/a", "/s", "/st"]
    return arr_utils.ArrayContains(commands, input)
}

function HandleHelp() {
    for line : cfg.REPL_HELP_TEXT {
        <: line + "\n"
    }
}

function HandleAbout() {
    for line : cfg.REPL_ABOUT_TEXT {
        <: line + "\n"
    }
}

function HandleVersion() {
    <: %"A-Lang REPL v{cfg.REPL_VERSION}\n"
}

function HandleCommand(cmd) {
    if cmd == "/" {
        HandleHelp()
        return "continue"
    }
    if cmd == "/help" {
        HandleHelp()
        return "continue"
    }
    if cmd == "/h" {
        HandleHelp()
        return "continue"
    }
    if cmd == "/quit" {
        return "quit"
    }
    if cmd == "/q" {
        return "quit"
    }
    if cmd == "/about" {
        HandleAbout()
        return "continue"
    }
    if cmd == "/a" {
        HandleAbout()
        return "continue"
    }
    if cmd == "/version" {
        HandleVersion()
        return "continue"
    }
    if cmd == "/v" {
        HandleVersion()
        return "continue"
    }
    if cmd == "/clear" {
        return "clear"
    }
    if cmd == "/c" {
        return "clear"
    }
    if cmd == "/history" {
        return "history"
    }
    if cmd == "/hi" {
        return "history"
    }
    if cmd == "/specials" {
        return "specials"
    }
    if cmd == "/s" {
        return "specials"
    }
    if cmd == "/status" {
        return "status"
    }
    if cmd == "/st" {
        return "status"
    }
    <: %"Unknown command: {cmd}\n"
    <: "Type /help for available commands.\n"
    return "continue"
}
