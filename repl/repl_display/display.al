#!al
# Display formatting for the REPL
# Handles output formatting, welcome/exit messages, result display

import ../repl_core/config as cfg

function display_welcome() {
    <: "\n"
    <: "========================================\n"
    <: %"  {cfg.REPL_WELCOME_MSG}\n"
    <: %"  {cfg.REPL_WELCOME_DETAIL}\n"
    <: "========================================\n"
    <: "\n"
}

function display_exit() {
    <: "\n"
    <: %"{cfg.REPL_EXIT_MSG}\n"
}

function display_result(value) {
    value_str = %"{value}"
    if value_str != "void" {
        <: %"=> {value}\n"
    }
}

function display_result_typed(value) {
    <: %"=> {value} (type: inferred)\n"
}

function display_error(msg) {
    <: %"!! Error: {msg}\n"
}

function display_input_echo(cmd_num, input) {
    <: %"[{cmd_num}] {input}\n"
}

function display_separator() {
    <: "---\n"
}

function display_prompt(prompt) {
    <: prompt
}

function display_blank_line() {
    <: "\n"
}

function format_array_display(arr) {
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

function format_multiline(msg_lines) {
    for line : msg_lines {
        <: line + "\n"
    }
}
