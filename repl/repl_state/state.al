#!al
# REPL session state management
# Using global variables instead of classes for module compatibility

import repl_core/config as cfg

# Global state variables
repl_running = true
repl_commands = []
repl_results = []
repl_cmd_count = 0
repl_result_count = 0
repl_r1 = ""
repl_r2 = ""
repl_r3 = ""
repl_last_error = ""
repl_error_count = 0
repl_input_count = 0

function repl_init() {
    repl_running = true
    repl_commands = []
    repl_results = []
    repl_cmd_count = 0
    repl_result_count = 0
    repl_r1 = ""
    repl_r2 = ""
    repl_r3 = ""
    repl_last_error = ""
    repl_error_count = 0
    repl_input_count = 0
}

function repl_add_command(cmd) {
    repl_commands = repl_commands + [cmd]
    repl_cmd_count += 1
}

function repl_add_result(result) {
    repl_results = repl_results + [result]
    repl_result_count += 1
}

function repl_process_input(input) {
    # Process a line of input, returns true to continue
    <: f"[DEBUG] process_input called with: {input}, len={input.len}\n"
    if input.len == 0 {
        <: "[DEBUG] empty input, skipping\n"
        return true
    }

    repl_input_count += 1
    <: f"[DEBUG] input_count after +=: {repl_input_count}\n"
    repl_add_command(input)

    # Rotate specials
    repl_r3 = repl_r2
    repl_r2 = repl_r1
    repl_r1 = input

    <: f"=> {input}\n"
    return true
}

function repl_show_history() {
    <: f"=== Command History ({repl_cmd_count} entries) ===\n"
    i = 1
    for cmd : repl_commands {
        <: f"  [{i}] {cmd}\n"
        i += 1
    }
    <: f"=== Result History ({repl_result_count} entries) ===\n"
    i = 1
    for result : repl_results {
        <: f"  [{i}] {result}\n"
        i += 1
    }
}

function repl_show_specials() {
    <: "REPL Special Variables:\n"
    <: f"  *1 = {repl_r1}\n"
    <: f"  *2 = {repl_r2}\n"
    <: f"  *3 = {repl_r3}\n"
    if repl_error_count > 0 {
        <: f"  *e = {repl_last_error}\n"
    } else {
        <: "  *e = (no errors)\n"
    }
}

function repl_show_status() {
    <: f"Inputs processed: {repl_input_count}\n"
    <: f"Commands in history: {repl_cmd_count}\n"
    <: f"Results in history: {repl_result_count}\n"
}

function repl_clear() {
    repl_commands = []
    repl_results = []
    repl_cmd_count = 0
    repl_result_count = 0
    repl_r1 = ""
    repl_r2 = ""
    repl_r3 = ""
    repl_last_error = ""
    repl_error_count = 0
    repl_input_count = 0
}

function repl_is_running() {
    return repl_running
}

function repl_stop() {
    repl_running = false
}