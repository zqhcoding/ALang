# Multi-turn REPL outer loop for the ReAct agent.
# Mirrors repl.py from Simple-ReAct-Agent.

import react

BANNER = %"Local ReAct agent (Llama 3.2 3B via Ollama).\nType a question. Multi-turn: each follow-up sees the full prior conversation.\nCommands: 'quit' or Ctrl-D to exit, '/clear' to clear history, '/history' to dump messages."

function main() {
    <: BANNER
    <: "\n"
    messages = []
    messages.append({"role": "system", "content": react.SYSTEM_PROMPT})
    empty_count = 0

    while true {
        try {
            <: "user> "
            user = readline()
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
            empty_count = empty_count + 1
            # After 1 consecutive empty read, assume EOF and exit
            if empty_count > 1 {
                return
            }
            continue
        }
        empty_count = 0

        if user == "quit" || user == "exit" { return }

        if user == "/clear" {
            messages = []
            messages.append({"role": "system", "content": react.SYSTEM_PROMPT})
            <: "(history cleared)\n"
            continue
        }

        if user == "/history" {
            i = 0
            for msg : messages {
                role_str = msg["role"]
                content_str = msg["content"].replace("\n", "\\n")
                if content_str.len > 1000 {
                    content_str = content_str.slice(0, 1000) + "..."
                }
                <: %"[{i}] {role_str}: {content_str}\n"
                i += 1
            }
            continue
        }

        messages.append({"role": "user", "content": user})
        answer = react.agent_turn(messages, 8)
        <: %"\nassistant> {answer}\n"
    }
}

main()
