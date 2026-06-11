# Multi-turn REPL outer loop for the ReAct agent.
# Mirrors repl.py from Simple-ReAct-Agent.

import agent/react
import agent/ui

function main() {
    ui.PrintBanner()
    messages = []
    messages.append({"role": "system", "content": react.SYSTEM_PROMPT})
    emptyCount = 0

    while true {
        try {
            ui.PrintUserPrompt()
            user = readLine()
        } catch e {
            <: "\n"
            return
        }

        if user == void {
            <: "\n"
            return
        }

        user = user.trim()
        if user.len == 0 {
            emptyCount = emptyCount + 1
            # After 1 consecutive empty read, assume EOF and exit
            if emptyCount > 1 {
                return
            }
            continue
        }
        emptyCount = 0

        if user == "quit" || user == "exit" { return }

        if user == "/clear" {
            messages = []
            messages.append({"role": "system", "content": react.SYSTEM_PROMPT})
            ui.PrintClear()
            continue
        }

        if user == "/history" {
            ui.PrintHistory(messages)
            continue
        }

        messages.append({"role": "user", "content": user})
        answer = react.AgentTurn(messages, 8)
        ui.PrintAssistant(answer)
    }
}

main()