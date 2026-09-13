#!al
# Core REPL loop logic
# Uses eval() for expression evaluation

import config as cfg
import commands as cmd
import ../repl_display/display as disp

# State variables (module-level, managed inline)
replRunning = true
replCommands = []
replCmdCount = 0
replR1 = ""
replR2 = ""
replR3 = ""
replInputCount = 0

function ReplLoop() {
    # All seven state variables are module globals mutated across loop
    # iterations and read by the Show* helpers; without extern the stores
    # would shadow them here (loop condition, quit handling and history
    # would all keep reading stale globals).
    extern replRunning
    extern replCommands
    extern replCmdCount
    extern replR1
    extern replR2
    extern replR3
    extern replInputCount
    replRunning = true
    replCommands = []
    replCmdCount = 0
    replR1 = ""
    replR2 = ""
    replR3 = ""
    replInputCount = 0

    disp.DisplayWelcome()

    while replRunning {
        <: cfg.REPL_PROMPT

        inputStr = readLine()

        if cmd.IsReplCommand(inputStr) {
            result = cmd.HandleCommand(inputStr)
            if result == "quit" {
                replRunning = false
                break
            }
            if result == "clear" {
                replCommands = []
                replCmdCount = 0
                replR1 = ""
                replR2 = ""
                replR3 = ""
                replInputCount = 0
                <: "History and state cleared.\n"
            }
            if result == "history" {
                ShowHistory()
            }
            if result == "specials" {
                ShowSpecials()
            }
            if result == "status" {
                ShowStatus()
            }
            continue
        }

        if inputStr.len == 0 {
            continue
        }

        replInputCount += 1
        replCommands = replCommands + [inputStr]
        replCmdCount += 1

        replR3 = replR2
        replR2 = replR1
        replR1 = inputStr

        result = eval(inputStr)
        disp.DisplayResult(result)
    }

    disp.DisplayExit()
}

function ShowHistory() {
    <: %"=== Command History ({replCmdCount} entries) ===\n"
    i = 1
    for c : replCommands {
        <: %"  [{i}] {c}\n"
        i += 1
    }
}

function ShowSpecials() {
    <: "REPL Special Variables:\n"
    <: %"  *1 = {replR1}\n"
    <: %"  *2 = {replR2}\n"
    <: %"  *3 = {replR3}\n"
}

function ShowStatus() {
    <: %"Inputs processed: {replInputCount}\n"
    <: %"Commands in history: {replCmdCount}\n"
}
