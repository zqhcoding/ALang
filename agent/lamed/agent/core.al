# Agent loop: one user turn -> Thought/Action/Observation cycles -> answer.

import llm
import _config
import prompt
import ../tools/tools
import ui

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
        return [thought, void, ""]
    }

    name = afterAction.slice(0, bracketOpen).trim()
    if name.len == 0 {
        return [thought, void, ""]
    }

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

    step = 1
    while step <= _maxSteps {
        reply = llm.Chat(messages, _stop, _temperature)
        messages.append({"role": "assistant", "content": reply})

        parsed = ParseAction(reply)
        thought = parsed[0]
        actionName = parsed[1]
        arg = parsed[2]

        ui.PrintThought(thought)

        if actionName == void {
            ui.PrintNoAction()
            if thought.len > 0 {
                return thought
            }
            return reply.trim()
        }

        ui.PrintAction(actionName, arg)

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
        ui.PrintObservation(preview)

        messages.append({"role": "user", "content": "Observation: " + observation})
        step = step + 1
    }

    ui.PrintMaxSteps()
    return "(stopped: maxSteps reached without finish)"
}