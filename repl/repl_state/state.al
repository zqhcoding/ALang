#!al
# REPL session state management
# Using global variables instead of classes for module compatibility

import ../repl_core/config as cfg

# Global state variables
replRunning = true
replCommands = []
replResults = []
replCmdCount = 0
replResultCount = 0
replR1 = ""
replR2 = ""
replR3 = ""
replLastError = ""
replErrorCount = 0
replInputCount = 0

function ReplInit() {
    replRunning = true
    replCommands = []
    replResults = []
    replCmdCount = 0
    replResultCount = 0
    replR1 = ""
    replR2 = ""
    replR3 = ""
    replLastError = ""
    replErrorCount = 0
    replInputCount = 0
}

function ReplAddCommand(cmd) {
    replCommands = replCommands + [cmd]
    replCmdCount += 1
}

function ReplAddResult(result) {
    replResults = replResults + [result]
    replResultCount += 1
}

function ReplProcessInput(input) {
    if input.len == 0 {
        return true
    }
    replInputCount += 1
    ReplAddCommand(input)
    replR3 = replR2
    replR2 = replR1
    replR1 = input
    <: %"=> {input}\n"
    return true
}

function ReplShowHistory() {
    <: %"=== Command History ({replCmdCount} entries) ===\n"
    i = 1
    for cmd : replCommands {
        <: %"  [{i}] {cmd}\n"
        i += 1
    }
    <: %"=== Result History ({replResultCount} entries) ===\n"
    i = 1
    for result : replResults {
        <: %"  [{i}] {result}\n"
        i += 1
    }
}

function ReplShowSpecials() {
    <: "REPL Special Variables:\n"
    <: %"  *1 = {replR1}\n"
    <: %"  *2 = {replR2}\n"
    <: %"  *3 = {replR3}\n"
    if replErrorCount > 0 {
        <: %"  *e = {replLastError}\n"
    } else {
        <: "  *e = (no errors)\n"
    }
}

function ReplShowStatus() {
    <: %"Inputs processed: {replInputCount}\n"
    <: %"Commands in history: {replCmdCount}\n"
    <: %"Results in history: {replResultCount}\n"
}

function ReplClear() {
    replCommands = []
    replResults = []
    replCmdCount = 0
    replResultCount = 0
    replR1 = ""
    replR2 = ""
    replR3 = ""
    replLastError = ""
    replErrorCount = 0
    replInputCount = 0
}

function ReplIsRunning() {
    return replRunning
}

function ReplStop() {
    replRunning = false
}
