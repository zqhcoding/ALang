#!al
# Display formatting for the REPL
# Handles output formatting, welcome/exit messages, result display

import repl_core/config as cfg

function display_welcome() {
    # Display welcome banner on REPL startup
    <: "\n"
    <: "========================================\n"
    <: f"  {cfg.REPL_WELCOME_MSG}\n"
    <: f"  {cfg.REPL_WELCOME_DETAIL}\n"
    <: "========================================\n"
    <: "\n"
}

function display_exit() {
    # Display exit message
    <: "\n"
    <: f"{cfg.REPL_EXIT_MSG}\n"
}

function display_result(value) {
    # Format and display an evaluation result
    <: f"=> {value}\n"
}

function display_result_typed(value) {
    # Display a result with type annotation
    <: f"=> {value} (type: inferred)\n"
}

function display_error(msg) {
    # Format and display an error message with emphasis
    <: f"!! Error: {msg}\n"
}

function display_input_echo(cmd_num, input) {
    # Echo the user's input with command number
    <: f"[{cmd_num}] {input}\n"
}

function display_separator() {
    # Display a visual separator
    <: "---\n"
}

function display_prompt(prompt) {
    # Display the REPL prompt
    <: prompt
}

function display_blank_line() {
    # Display a blank line
    <: "\n"
}

function format_array_display(arr) {
    # Format an array for display
    <: "["
    idx = 0
    for element : arr {
        if idx > 0 {
            <: ", "
        }
        <: f"{element}"
        idx += 1
    }
    <: "]\n"
}

function format_multiline(msg_lines) {
    # Display a multi-line message from an array of strings
    for line : msg_lines {
        <: line + "\n"
    }
}