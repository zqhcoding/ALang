# Multi-turn REPL outer loop.

import agent/core
import agent/ui
import agent/status
import agent/style

function main() {
    ui.PrintBanner()
    messages = []
    messages.append({"role": "system", "content": core.SYSTEM_PROMPT})
    emptyCount = 0

    while true {
        try {
            ui.PrintInputBox()
            user = readLine()
        } catch e {
            <: "\n\n"
            return
        }

        if user == void {
            <: "\n\n"
            return
        }

        user = user.trim()
        if user.len == 0 {
            emptyCount = emptyCount + 1
            if emptyCount > 1 {
                <: "\n\n"
                return
            }
            continue
        }
        emptyCount = 0

        if user == "quit" || user == "exit" {
            <: "\n\n"
            return
        }

        if user == "/clear" {
            messages = []
            messages.append({"role": "system", "content": core.SYSTEM_PROMPT})
            ui.PrintClear()
            continue
        }

        if user == "/history" {
            ui.PrintHistory(messages)
            continue
        }

        # Replace the input box with the user's query line.
        # After readLine, cursor is on the bottom border line (readLine wrote \r\n).
        # Move up to the top border, clear all 3 box lines, print user query.
        <: style.CURSOR_UP1
        <: style.CURSOR_UP1
        <: style.CLEAR_LINE
        <: "\n"
        <: style.CLEAR_LINE
        ui.PrintUserPrompt()
        <: user + "\n"
        <: style.CLEAR_LINE
        <: "\n"

        messages.append({"role": "user", "content": user})
        status.SetUserQuery(user)
        try {
            <: style.HIDE_CURSOR
            answerCo = co core.AgentTurn(messages, 8)
            spinCo = co status.SpinnerRun()
            answer = answerCo.result
            status.Stop()
            spinCo.result
            <: style.CLEAR_LINE
            <: style.SHOW_CURSOR
        } catch e {
            status.Stop()
            <: style.CLEAR_LINE
            <: style.SHOW_CURSOR
            <: style.C_WARN + e + style.RESET + chr(10)
            throw
        }
        ui.PrintAssistant(answer)
    }
}

main()