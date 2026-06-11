# Inner ReAct loop: one user turn -> Thought/Action/Observation cycles -> answer.
# Mirrors react.py from Simple-ReAct-Agent.

import llm
import _config
import prompt
import ../tools/tools
import style

_cfg = _config.GetConfig()
if _cfg.has("systemPrompt") && _cfg["systemPrompt"] != void && _cfg["systemPrompt"].len > 0 {
    SYSTEM_PROMPT = _cfg["systemPrompt"]
} else {
    SYSTEM_PROMPT = prompt.DEFAULT_SYSTEM_PROMPT
}

function ParseAction(text) {
    actionPos = text.find("Action:")
    if actionPos == -1 {
        return [text.trim(), void, void]
    }

    thought = text.slice(0, actionPos).trim()
    if thought.startsWith("Thought:") {
        thought = thought.slice(8).trim()
    }

    afterAction = text.slice(actionPos + 7).trim()

    bracketOpen = afterAction.find("[")
    if bracketOpen == -1 {
        return [thought, afterAction, ""]
    }

    name = afterAction.slice(0, bracketOpen).trim()
    bracketClose = afterAction.find("]")
    if bracketClose != -1 && bracketClose > bracketOpen {
        arg = afterAction.slice(bracketOpen + 1, bracketClose).trim()
    } else {
        arg = ""
    }

    return [thought, name, arg]
}

function AgentTurn(messages, maxSteps) {
    _cfg = _config.GetConfig()
    _stop = ["Observation:"]
    if _cfg.has("stop") && _cfg["stop"] != void {
        _stop = _cfg["stop"]
    }
    _temperature = 0.0
    if _cfg.has("temperature") && _cfg["temperature"] != void {
        _temperature = _cfg["temperature"]
    }
    _maxSteps = maxSteps
    if _cfg.has("maxSteps") && _cfg["maxSteps"] != void {
        _maxSteps = _cfg["maxSteps"]
    }

    style.ColorPrint(style.ANSI_GRAY, "---\n")
    step = 1
    while step <= _maxSteps {
        reply = llm.Chat(messages, _stop, _temperature)
        messages.append({"role": "assistant", "content": reply})

        parsed = ParseAction(reply)
        thought = parsed[0]
        actionName = parsed[1]
        arg = parsed[2]

        style.ColorPrint(style.ANSI_GRAY, %"# {step}: thought: {thought}\n")

        if actionName == void {
            style.ColorPrint(style.ANSI_DIM + style.ANSI_YELLOW, %"# {step}: (no action - using reply as final)\n")
            if thought.len > 0 {
                return thought
            }
            return reply.trim()
        }

        style.ColorPrintBold(style.ANSI_GRAY, %"# {step}: action:  {actionName}[{arg}]\n")

        if actionName == "finish" {
            return arg
        }

        try {
            observation = tools.Dispatch(actionName, arg)
        } catch exc {
            observation = "Error from " + actionName + ": " + exc
        }

        preview = observation
        if observation.len > 120 {
            preview = observation.slice(0, 120) + "..."
        }
        style.ColorPrint(style.ANSI_GRAY, %"# {step}: observation: {preview}\n")

        messages.append({"role": "user", "content": "Observation: " + observation})
        step = step + 1
    }
    style.ColorPrint(style.ANSI_GRAY, "---\n")

    return "(stopped: maxSteps reached without finish)"
}
