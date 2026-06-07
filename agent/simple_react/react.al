# Inner ReAct loop: one user turn -> Thought/Action/Observation cycles -> answer.
# Mirrors react.py from Simple-ReAct-Agent.

import llm
import tools

_TOOL_DOCS = tools.Docs()
SYSTEM_PROMPT = %"You are a ReAct agent. Answer questions by interleaving short Thoughts and Actions.\n\nAvailable actions:\n{_TOOL_DOCS}\n\nOUTPUT FORMAT (every assistant message must follow this exactly):\nThought: <one short sentence of reasoning>\nAction: <actionName>[<input>]\n\nAfter writing one Action, STOP. The environment will reply with an Observation as a user message. Then continue with another Thought / Action. When you have the final answer, use finish[...].\n\nIf a tool can answer part of a question, use it first instead of answering from memory.\n\nIf an Observation starts with 'Error from', treat it as feedback: analyze what went wrong and try a different Action. Do not finish[Error] on the first failure."

function ParseAction(text) {
    # TODO: no regex; using find/slice instead of
    #       re.compile(r"Action:\s*(\w+)\s*\[(.*?)\]", re.DOTALL).search()
    actionPos = text.find("Action:")
    if actionPos == -1 {
        return [text.trim(), void, void]
    }

    thought = text.slice(0, actionPos).trim()
    # TODO: no regex; using startswith/slice instead of
    #       re.sub(r"^\s*Thought:\s*", "", thought, count=1).strip()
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
    step = 1
    while step <= maxSteps {
        reply = llm.Chat(messages, ["Observation:"], 0.0)
        messages.append({"role": "assistant", "content": reply})

        parsed = ParseAction(reply)
        thought = parsed[0]
        actionName = parsed[1]
        arg = parsed[2]

        <: %"[step {step}] thought: {thought}\n"

        if actionName == void {
            <: %"[step {step}] (no action - using reply as final)\n"
            if thought.len > 0 {
                return thought
            }
            return reply.trim()
        }

        <: %"[step {step}] action:  {actionName}[{arg}]\n"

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
        <: %"[step {step}] observ:  {preview}\n"

        messages.append({"role": "user", "content": "Observation: " + observation})
        step = step + 1
    }

    return "(stopped: maxSteps reached without finish)"
}
