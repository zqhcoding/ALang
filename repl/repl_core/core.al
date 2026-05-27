#!al
# Core REPL loop logic
# Uses eval() for expression evaluation

import config as cfg
import commands as cmd
import ../repl_display/display as disp

# State variables (module-level, managed inline)
repl_running = true
repl_commands = []
repl_cmd_count = 0
repl_r1 = ""
repl_r2 = ""
repl_r3 = ""
repl_input_count = 0

function repl_loop() {
    repl_running = true
    repl_commands = []
    repl_cmd_count = 0
    repl_r1 = ""
    repl_r2 = ""
    repl_r3 = ""
    repl_input_count = 0

    disp.display_welcome()

    while repl_running {
        <: cfg.REPL_PROMPT

        input_str = readline()

        if cmd.is_repl_command(input_str) {
            result = cmd.handle_command(input_str)
            if result == "quit" {
                repl_running = false
                break
            }
            if result == "clear" {
                repl_commands = []
                repl_cmd_count = 0
                repl_r1 = ""
                repl_r2 = ""
                repl_r3 = ""
                repl_input_count = 0
                <: "History and state cleared.\n"
            }
            if result == "history" {
                show_history()
            }
            if result == "specials" {
                show_specials()
            }
            if result == "status" {
                show_status()
            }
            continue
        }

        if input_str.len == 0 {
            continue
        }

        repl_input_count += 1
        repl_commands = repl_commands + [input_str]
        repl_cmd_count += 1

        repl_r3 = repl_r2
        repl_r2 = repl_r1
        repl_r1 = input_str

        result = eval(input_str)
        disp.display_result(result)
    }

    disp.display_exit()
}

function show_history() {
    <: %"=== Command History ({repl_cmd_count} entries) ===\n"
    i = 1
    for c : repl_commands {
        <: %"  [{i}] {c}\n"
        i += 1
    }
}

function show_specials() {
    <: "REPL Special Variables:\n"
    <: %"  *1 = {repl_r1}\n"
    <: %"  *2 = {repl_r2}\n"
    <: %"  *3 = {repl_r3}\n"
}

function show_status() {
    <: %"Inputs processed: {repl_input_count}\n"
    <: %"Commands in history: {repl_cmd_count}\n"
}
