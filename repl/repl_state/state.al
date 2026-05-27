#!al
# REPL session state management
# Using global variables instead of classes for module compatibility

import ../repl_core/config as cfg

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
    if input.len == 0 {
        return true
    }
    repl_input_count += 1
    repl_add_command(input)
    repl_r3 = repl_r2
    repl_r2 = repl_r1
    repl_r1 = input
    <: %"=> {input}\n"
    return true
}

function repl_show_history() {
    <: %"=== Command History ({repl_cmd_count} entries) ===\n"
    i = 1
    for cmd : repl_commands {
        <: %"  [{i}] {cmd}\n"
        i += 1
    }
    <: %"=== Result History ({repl_result_count} entries) ===\n"
    i = 1
    for result : repl_results {
        <: %"  [{i}] {result}\n"
        i += 1
    }
}

function repl_show_specials() {
    <: "REPL Special Variables:\n"
    <: %"  *1 = {repl_r1}\n"
    <: %"  *2 = {repl_r2}\n"
    <: %"  *3 = {repl_r3}\n"
    if repl_error_count > 0 {
        <: %"  *e = {repl_last_error}\n"
    } else {
        <: "  *e = (no errors)\n"
    }
}

function repl_show_status() {
    <: %"Inputs processed: {repl_input_count}\n"
    <: %"Commands in history: {repl_cmd_count}\n"
    <: %"Results in history: {repl_result_count}\n"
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
