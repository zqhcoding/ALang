#!al
# Display formatting for the REPL
# Handles output formatting, welcome/exit messages, result display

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
    valueStr = %"{value}"
    if valueStr != "void" {
        <: %"=> {value}\n"
    }
}

function DisplayResultTyped(value) {
    <: %"=> {value} (type: inferred)\n"
}

function DisplayError(msg) {
    <: %"!! Error: {msg}\n"
}

function DisplayInputEcho(cmdNum, input) {
    <: %"[{cmdNum}] {input}\n"
}

function DisplaySeparator() {
    <: "---\n"
}

function DisplayPrompt(prompt) {
    <: prompt
}

function DisplayBlankLine() {
    <: "\n"
}

function FormatArrayDisplay(arr) {
    <: "["
    idx = 0
    for element : arr {
        if idx > 0 {
            <: ", "
        }
        <: %"{element}"
        idx += 1
    }
    <: "]\n"
}

function FormatMultiline(msgLines) {
    for line : msgLines {
        <: line + "\n"
    }
}
