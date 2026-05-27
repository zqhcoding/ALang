#!al
# History management for the REPL
# Tracks past commands and results

import repl_utils/array_utils as arr_utils

class History {
    commands = []
    results = []
    cmd_count = 0
    result_count = 0

    function AddCommand(cmd) {
        # Add a command to history
        this.commands = arr_utils.array_append(this.commands, cmd)
        this.cmd_count += 1
    }

    function AddResult(result) {
        # Add a result to history
        this.results = arr_utils.array_append(this.results, result)
        this.result_count += 1
    }

    function GetLastResult() {
        # Get the most recent result (simulates *1)
        if this.result_count == 0 {
            return ""
        }
        return arr_utils.array_last(this.results)
    }

    function GetResult(n) {
        # Get the nth most recent result
        # n=1 is last result (*1), n=2 is second-last (*2), etc.
        if n > this.result_count {
            return ""
        }
        if n <= 0 {
            return ""
        }
        idx = this.result_count - n
        return this.results[idx]
    }

    function GetLastCommand() {
        # Get the most recent command
        if this.cmd_count == 0 {
            return ""
        }
        return arr_utils.array_last(this.commands)
    }

    function GetCommand(n) {
        # Get the nth command (1-based)
        if n > this.cmd_count {
            return ""
        }
        if n <= 0 {
            return ""
        }
        idx = n - 1
        return this.commands[idx]
    }

    function Show() {
        # Display all history entries
        <: %"=== Command History ({this.cmd_count} entries) ===\n"
        i = 1
        for cmd : this.commands {
            <: %"  [{i}] {cmd}\n"
            i += 1
        }
        <: %"=== Result History ({this.result_count} entries) ===\n"
        i = 1
        for result : this.results {
            <: %"  [{i}] {result}\n"
            i += 1
        }
    }

    function Clear() {
        # Clear all history
        this.commands = []
        this.results = []
        this.cmd_count = 0
        this.result_count = 0
    }

    function CommandCount() {
        return this.cmd_count
    }

    function ResultCount() {
        return this.result_count
    }
}