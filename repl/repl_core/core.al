#!al
# Core REPL loop logic
# Contains all state management inline

import repl_core/config as cfg
import repl_core/commands as cmd
import repl_display/display as disp

# State variables (module-level, managed inline)
repl_running = true
repl_commands = []
repl_cmd_count = 0
repl_r1 = ""
repl_r2 = ""
repl_r3 = ""
repl_input_count = 0

function is_empty_string(s) {
    # Only works for string type - returns true if string is empty
    return s.len == 0
}

function repl_loop() {
    # Initialize state
    repl_running = true
    repl_commands = []
    repl_cmd_count = 0
    repl_r1 = ""
    repl_r2 = ""
    repl_r3 = ""
    repl_input_count = 0

    # Display welcome message
    disp.display_welcome()

    # Main loop
    while repl_running {
        # Display prompt
        <: cfg.REPL_PROMPT

        # Read input from user
        input = >:input

        # Convert to string representation for command matching and history
        # >:input auto-detects type: string, int, or float
        # We need to handle all three types
        input_str = ""
        # Try to detect type by checking properties
        # If it has .len, it's a string (int and float don't have .len)
        # We use f-string to format any type as string
        input_str = %"{input}"

        # Check if REPL command (commands start with :)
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

        # Skip empty string input (non-string types like int/float are never empty)
        # We check input_str length instead of comparing input with ""
        # to avoid cross-type comparison errors
        if input_str.len == 0 {
            continue
        }

        # Process the input inline
        repl_input_count += 1
        repl_commands = repl_commands + [input_str]
        repl_cmd_count += 1

        # Rotate specials
        repl_r3 = repl_r2
        repl_r2 = repl_r1
        repl_r1 = input_str

        # Display result
        <: %"=> {input}\n"
    }

    # Display exit message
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