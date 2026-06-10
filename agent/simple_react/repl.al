# Multi-turn REPL outer loop for the ReAct agent.
# Mirrors repl.py from Simple-ReAct-Agent.

import agent/react
import agent/style

BANNER = %"Local ReAct agent (Qwen3 8B via Ollama).\nType a question. Multi-turn: each follow-up sees the full prior conversation.\nCommands: 'quit' or Ctrl-D to exit, '/clear' to clear history, '/history' to dump messages."

function main() {
    style.ColorPrintBold(style.ANSI_CYAN, BANNER)
    <: "\n"
    messages = []
    messages.append({"role": "system", "content": react.SYSTEM_PROMPT})
    emptyCount = 0

    while true {
        try {
            style.ColorPrintBold(style.ANSI_GREEN, "user> ")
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
            style.ColorPrint(style.ANSI_YELLOW, "(history cleared)\n")
            continue
        }

        if user == "/history" {
            i = 0
            for msg : messages {
                roleStr = msg["role"]
                contentStr = msg["content"].replace("\n", "\\n")
                if contentStr.len > 1000 {
                    contentStr = contentStr.slice(0, 1000) + "..."
                }
                style.ColorPrintBold(style.ANSI_CYAN, %"[{i}] {roleStr}: ")
                <: contentStr + "\n"
                i += 1
            }
            continue
        }

        messages.append({"role": "user", "content": user})
        answer = react.AgentTurn(messages, 8)
        style.ColorPrintBold(style.ANSI_BLUE, %"\nassistant> {answer}\n")
    }
}

main()
