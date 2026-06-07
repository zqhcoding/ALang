#!al
# History management for the REPL
# Tracks past commands and results

import ../repl_utils/array_utils as arr_utils

class History {
    commands = []
    results = []
    cmdCount = 0
    resultCount = 0

    function AddCommand(cmd) {
        this.commands = arr_utils.ArrayAppend(this.commands, cmd)
        this.cmdCount += 1
    }

    function AddResult(result) {
        this.results = arr_utils.ArrayAppend(this.results, result)
        this.resultCount += 1
    }

    function GetLastResult() {
        if this.resultCount == 0 {
            return ""
        }
        return arr_utils.ArrayLast(this.results)
    }

    function GetResult(n) {
        if n > this.resultCount {
            return ""
        }
        if n <= 0 {
            return ""
        }
        idx = this.resultCount - n
        return this.results[idx]
    }

    function GetLastCommand() {
        if this.cmdCount == 0 {
            return ""
        }
        return arr_utils.ArrayLast(this.commands)
    }

    function GetCommand(n) {
        if n > this.cmdCount {
            return ""
        }
        if n <= 0 {
            return ""
        }
        idx = n - 1
        return this.commands[idx]
    }

    function Show() {
        <: %"=== Command History ({this.cmdCount} entries) ===\n"
        i = 1
        for cmd : this.commands {
            <: %"  [{i}] {cmd}\n"
            i += 1
        }
        <: %"=== Result History ({this.resultCount} entries) ===\n"
        i = 1
        for result : this.results {
            <: %"  [{i}] {result}\n"
            i += 1
        }
    }

    function Clear() {
        this.commands = []
        this.results = []
        this.cmdCount = 0
        this.resultCount = 0
    }

    function CommandCount() {
        return this.cmdCount
    }

    function ResultCount() {
        return this.resultCount
    }
}
